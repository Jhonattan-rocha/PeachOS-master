# 10. Sockets: a rede para os programas

> As decisões de longo prazo estão no [desenho da rede](../design/rede.md)
> (R1 e R6). Este documento explica o que a etapa 4b implementou: sockets
> **UDP** com a interface do Unix, o loopback, o `ifconfig` e o programa
> `udp`. A pilha embaixo (Ethernet, ARP, IPv4, DHCP) está em
> [rede](09-rede.md).

```
0:/> udp send 10.0.2.2 5000 ola do PeachOS
de 10.0.2.2:5000 (19 bytes): eco: ola do PeachOS
0:/> ifconfig
eth0  e1000  MAC 52:54:00:12:34:56  link ok
      inet 10.0.2.15/24  gateway 10.0.2.2  dns 10.0.2.3
      DHCP: servidor 10.0.2.2, emprestimo de 86400 s
      rx 7 pacotes (2013 bytes)  tx 6 pacotes (1913 bytes)
lo    inet 127.0.0.1/8 (loopback)
```

## Sumário

1. [A ida: um `sendto` do programa ao cabo](#101-a-ida-um-sendto-do-programa-ao-cabo)
2. [A volta: do cabo ao `recvfrom`](#102-a-volta-do-cabo-ao-recvfrom)
3. [O socket é um descritor de arquivo](#103-o-socket-é-um-descritor-de-arquivo)
4. [A semântica do UDP](#104-a-semântica-do-udp)
5. [Esperar ou não: bloqueio, `MSG_DONTWAIT`, `SO_RCVTIMEO`](#105-esperar-ou-não-bloqueio-msg_dontwait-so_rcvtimeo)
6. [Loopback](#106-loopback)
7. [Por que os números do Linux](#107-por-que-os-números-do-linux)
8. [Usando](#108-usando)
9. [Testes](#109-testes)
10. [O que ainda falta](#1010-o-que-ainda-falta)

---

## 10.1 A ida: um `sendto` do programa ao cabo

```
programa    sendto(fd, "oi", 2, 0, (struct sockaddr*)&to, sizeof(to))
               │
libpeach    stub (peachos.asm): empilha os 6 argumentos, EAX = 38, int 0x80
               │
kernel      isr80h_command_sendto                       src/isr80h/net.c
               │  fd → process->files[fd] = 0x20000 + i → socket i
               │  copy_from_user: o endereço (16 bytes) e os dados (até 1472)
               ▼
            socket_sendto                               src/net/socket.c
               │  sem porta ainda? escolhe uma efêmera (49152, 49153...)
               │  broadcast sem SO_BROADCAST? -EACCES
               ▼
            net_send_udp_from                           src/net/net.c
               │  cabeçalho UDP + checksum (com o pseudo-cabeçalho IP)
               │  IPv4: para nós mesmos? volta pela entrada (loopback)
               │        senão: rota (mesma rede ou gateway) e ARP
               ▼
            e1000_send: descritor no anel de envio, a placa lê por DMA
```

São três camadas com papéis separados:

| Arquivo | Sabe de | Não sabe de |
|---|---|---|
| `src/isr80h/net.c` | processos, fds, memória do usuário, bloquear a tarefa | como o UDP funciona |
| `src/net/socket.c` | portas, `connect`, a fila de cada socket, os filtros | processos e memória do usuário |
| `src/net/net.c` | UDP, IPv4, rota, loopback | sockets (só uma tabela de portas com tratadores) |

Por isso `socket.c` roda inteiro nos testes de host, sobre a pilha de
verdade e uma placa de mentira; o que depende do processo é testado dentro do
PeachOS (`selftest sockets`).

## 10.2 A volta: do cabo ao `recvfrom`

```
placa (IRQ 11) → net_receive → IPv4 → udp_receive
                                         │ tabela de portas: 7000 → deliver(socket i)
                                         ▼
                                      deliver                 src/net/socket.c
                                         │ conectado e não é o par? descarta
                                         │ preso a outro endereço nosso? descarta
                                         │ fila cheia (8)? descarta e conta
                                         │ guarda: origem, porta, dados
                                         └ alguém esperando? socket_wakeup
                                                                 │
programa bloqueado em recvfrom ◄──── task_unblock ◄──────────────┘
   └ a syscall roda de novo, acha o datagrama, copy_to_user, sai da fila
```

O datagrama é copiado para a fila do socket **dentro da interrupção** da
placa, e só depois, quando o programa roda, para a memória dele. A fila tem
lugar para 8 datagramas de até 1472 bytes (~12 KiB por socket, alocados no
`socket()`).

`recvfrom` primeiro **olha** o datagrama (como um `MSG_PEEK`), copia para o
usuário e só então o tira da fila. Se a cópia falhar (um ponteiro inválido,
`-EFAULT`), o datagrama continua lá.

## 10.3 O socket é um descritor de arquivo

A tabela de arquivos do processo (`process->files`) guarda um número por fd.
A faixa do número diz o que ele é:

| Valor | O que é |
|---|---|
| `0` | livre |
| `1` a `128` | um arquivo aberto na VFS |
| `0x10000` | o console |
| `0x20000 + i` | o socket `i` (`src/net/socket.c`) |

Todos positivos, para não se confundirem com um código de erro. Com isso:

- `read` e `write` funcionam num socket: `read` é um `recv`; `write` é um
  `send` (precisa de `connect` antes, senão `-EDESTADDRREQ`).
- `close` fecha o socket e solta a porta.
- Quando o processo sai (por `exit`, Ctrl+C ou uma falha), o kernel fecha
  todos os fds dele, sockets inclusive. Um programa que esquece o `close` não
  deixa a porta presa.
- `lseek` dá `-ESEEK` e `readdir` dá `-ENOTDIR`, como no console.

Quando chegarem os pipes, um terceiro tipo nessa tabela pede uma tabela de
operações (`read`/`write`/`close` por tipo, como o `struct file_operations`
do Linux) em vez de um `if` por tipo em cada syscall. Com dois tipos
especiais, o `if` ainda é mais simples.

## 10.4 A semântica do UDP

É a do Unix. Quem já usou sockets no Linux não encontra surpresas.

- **Sem `bind`**, o primeiro `sendto` (ou `connect`) escolhe uma porta
  **efêmera** livre, de 49152 a 65535 (a faixa da IANA), em rodízio.
- **`bind`** só uma vez por socket (`-EINVARG` na segunda), numa porta livre
  (`-EADDRINUSE`) e num endereço desta máquina: `0.0.0.0` (qualquer um),
  `127.x.x.x` ou o IP que o DHCP deu (`-EADDRNOTAVAIL` para outro). A porta 68
  é do DHCP do kernel.
- **Preso a um endereço**, o socket só recebe o que foi para ele: um socket
  em `10.0.2.15:7000` não recebe broadcast; um em `127.0.0.1:7000` não recebe
  o que foi para `10.0.2.15:7000` e não pode falar com a rede (`-EINVARG`).
- **`connect`** num socket UDP não manda nada: fixa o destino padrão (para
  `send` e `write`) e passa a **filtrar** o que chega, aceitando só o par.
  `connect` com `AF_UNSPEC` desfaz.
- **Um datagrama por leitura.** Se o buffer for menor, o resto daquele
  datagrama é descartado (não vem na próxima leitura).
- **Fila cheia** (8 datagramas): o que chega é descartado e contado em
  `dropped`. O UDP não promete entrega; quem precisa de garantia retransmite,
  como o TFTP da etapa 4c.
- **Broadcast** (`255.255.255.255` ou o da rede) só com `SO_BROADCAST`
  ligado (`-EACCES` sem ele), para ninguém inundar a rede sem querer.
- **Maior datagrama: 1472 bytes** (1500 do quadro − 20 do IPv4 − 8 do UDP).
  O PeachOS não fragmenta pacotes IP; acima disso, `-EMSGSIZE`.
- **Um envio recusado não deixa rastro**: não prende porta efêmera.

Erros novos, no fim de `include/peachos/errno.h`:

| Código | Quando |
|---|---|
| `ENOTSOCK` | o fd é um arquivo ou o console |
| `EAFNOSUPPORT` | família que não é `AF_INET` |
| `EPROTONOSUPPORT` | `SOCK_STREAM` (TCP ainda não) ou protocolo que não é UDP |
| `EADDRINUSE` | a porta já tem dono |
| `EADDRNOTAVAIL` | o endereço do `bind` não é desta máquina |
| `ENETUNREACH` | sem placa ou sem endereço (o DHCP não terminou) |
| `EAGAIN` | nada a ler agora (`MSG_DONTWAIT`) ou o prazo venceu; ou uma fila interna cheia |
| `EDESTADDRREQ` | `send`/`write` sem `connect` |
| `EMSGSIZE` | mais de 1472 bytes |
| `EACCES` | broadcast sem `SO_BROADCAST` |
| `ENOPROTOOPT` | opção de `setsockopt` desconhecida |

## 10.5 Esperar ou não: bloqueio, `MSG_DONTWAIT`, `SO_RCVTIMEO`

Com a fila vazia, `recvfrom`:

- com **`MSG_DONTWAIT`**: volta na hora com `-EAGAIN`;
- com **`SO_RCVTIMEO`**: bloqueia até chegar um datagrama ou vencer o prazo
  (aí `-EAGAIN`, como no Unix);
- sem nada: bloqueia até chegar um datagrama.

Bloquear aqui é o mesmo mecanismo do teclado: a tarefa sai da fila do
escalonador e a syscall inteira roda de novo quando ela acorda. A diferença é
o prazo, que não pode recomeçar a cada volta; a explicação está em
[syscalls, 9.4](05-syscalls.md#94-reinício-com-prazo-recvfrom). Um prazo de
1 µs arredonda para cima (um tique do timer, 10 ms); só `{0, 0}` quer dizer
"sem prazo".

Enviar nunca bloqueia. Se o MAC do destino ainda não é conhecido, o pacote
espera o ARP numa fila de 4; com ela cheia, `-EAGAIN`.

## 10.6 Loopback

O que vai para `127.0.0.0/8` ou para o **nosso próprio IP** não sai pela
placa: volta para a entrada do IPv4 como se tivesse chegado. É a interface
`lo` do Linux, e funciona até sem placa.

- **Por que agora:** programas do Unix esperam que `127.0.0.1` funcione (um
  servidor local, um teste). E é o que permite testar os sockets **de dentro**
  do PeachOS sem depender de nada fora dele: o `selftest sockets` conversa
  consigo mesmo e com um processo ajudante pelo `127.0.0.1`.
- **A origem** de um pacote para `127.x.x.x` é `127.0.0.1`; para o nosso IP,
  é o nosso IP. Um socket preso a um endereço usa esse endereço.
- **Uma fila, não uma chamada direta.** Quem recebe pode responder na hora
  (um ping para `127.0.0.1` gera a resposta dentro da entrega). Se a entrega
  fosse uma chamada direta, a resposta entraria na entrega da resposta, e
  assim por diante. Por isso o pacote entra numa fila de 4, e quem começou a
  entregar entrega também o que entrou enquanto isso. A recursão nunca passa
  de um nível, e um pacote só sai da fila depois de entregue (nada o
  sobrescreve no meio).
- **Do cabo**, `127.x.x.x` (na origem ou no destino) é descartado: só pode
  ser falsificado (um pacote "marciano", RFC 1122).

## 10.7 Por que os números do Linux

Em `include/peachos/socket.h`, os **valores** e os **layouts** são os do
Linux i386: `AF_INET = 2`, `SOCK_DGRAM = 2`, `SOL_SOCKET = 1`,
`SO_RCVTIMEO = 20`, `MSG_DONTWAIT = 0x40`, `sockaddr_in` com 16 bytes,
`timeval` com 8.

Escolher **algum** valor era obrigatório, e esses não custam nada. Eles
poupam trabalho duas vezes:

- código portado que grava esses números (acontece) funciona como está;
- a camada de compatibilidade com o Linux da [etapa 7](../design/compatibilidade.md)
  repassa `socket(2, 2, 0)` e um `sockaddr_in` sem traduzir nada.

Os **códigos de erro** não seguem o Linux: são os do PeachOS, como em todas
as syscalls (a etapa 7 traduz esses, que já eram diferentes). E, como no
resto da libpeach, o erro volta no **próprio retorno**, negativo
(`-EADDRINUSE`), em vez de `-1` + `errno`. Uma camada POSIX para código
portado converte isso num lugar só (etapa 5).

Um detalhe que pega muita gente: no Unix, `INADDR_LOOPBACK` vale
`0x7f000001` na ordem **do host**, e o programa escreve
`htonl(INADDR_LOOPBACK)`. A libpeach segue isso. A ABI só define
`PEACHOS_INADDR_ANY` (0), que é igual nas duas ordens.

## 10.8 Usando

### Em C

```c
#include "sys/socket.h"
#include "arpa/inet.h"

int fd = socket(AF_INET, SOCK_DGRAM, 0);
struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(5000) };
inet_pton(AF_INET, "10.0.2.2", &to.sin_addr);
sendto(fd, "oi", 2, 0, (struct sockaddr*)&to, sizeof(to));

struct timeval tv = { 2, 0 };                     /* espera até 2 s */
setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
char buf[1472];
int n = recv(fd, buf, sizeof(buf), 0);            /* -EAGAIN se não vier */
close(fd);
```

Os cabeçalhos têm os nomes do POSIX (`sys/socket.h`, `netinet/in.h`,
`arpa/inet.h`, `sys/time.h`), para código portado compilar sem mudanças.
`inet_pton` aceita só a forma com quatro números, sem zeros à esquerda
(`010` seria octal em outras funções; o glibc também recusa).

### O programa `udp`

```
udp send [-w ms] HOST PORTA TEXTO...   envia e mostra a resposta (espera 2 s)
udp listen PORTA [N]                   mostra o que chega
udp echo PORTA [N]                     devolve cada datagrama a quem mandou
```

### Conversando com o computador (QEMU)

Na rede `user` do QEMU, **`10.0.2.2` é o próprio computador**: o que o
PeachOS manda para `10.0.2.2:5000` chega a quem escuta em `127.0.0.1:5000`
no host. Um servidor de eco em Python:

```python
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("127.0.0.1", 5000))
while True:
    data, peer = s.recvfrom(2048)
    s.sendto(b"eco: " + data, peer)
```

No outro sentido, o QEMU só deixa entrar o que for encaminhado
(`hostfwd=udp:127.0.0.1:15007-:7` na opção `-netdev user`): o host manda
para `127.0.0.1:15007` e chega na porta 7 do PeachOS, onde um `udp echo 7`
responde. É o que o teste `udp_com_o_host` faz.

## 10.9 Testes

| Onde | O que |
|---|---|
| `tests/unit/test_socket.c` (129) | sobre a pilha de verdade e a placa de mentira: abrir até encher a tabela, sem vazar memória; regras do `bind`; portas efêmeras (pular ocupada, dar a volta no fim); o quadro que sai no cabo, conferido byte a byte com checksums independentes; erros de envio sem efeito colateral; fila (PEEK, corte, cheia, vazio); filtros do `connect` e do endereço; conversa pelo loopback |
| `tests/unit/test_net.c` | o que a 4b mudou na pilha: loopback (o `/8`, o nosso IP, origem explícita, ping para si mesmo sem ir ao cabo), loopback sem placa, contadores, `127.x` vindo do cabo, fila do ARP cheia |
| `tests/unit/test_inet.c` (20) | `inet_pton`/`inet_ntop` da libpeach: válidos, 18 formas inválidas, ida e volta, buffer curto |
| `selftest sockets` | dentro do PeachOS, pelo `127.0.0.1`: as syscalls e seus erros, endereço truncado no `getsockname`, `-EFAULT` sem perder o datagrama, `read`/`write`, o prazo de 200 ms (nem antes, nem muito depois) e o de 1 µs, **bloqueio de verdade** (um processo ajudante manda depois de 300 ms) e o socket fechado pelo kernel quando o ajudante sai sem `close` |
| `sockets_no_kernel` | o `selftest sockets` e o `ifconfig`, no QEMU |
| `udp_com_o_host` | UDP de verdade com um programa em Python no host, nos dois sentidos (inclusive 1280 bytes com todos os valores de byte), e o tráfego gravado: checksums conferidos em Python e a porta efêmera no cabo |
| `sem_placa_de_rede` | sem placa: `ifconfig` só com o loopback, `udp send` para fora dá "rede inacessivel", e o `selftest sockets` passa inteiro |

**Mutação:** 41 mutantes, todos mortos. São 32 no `socket.c`, no `net.c` e
no `arp.c` (pegos pelos testes de host) e 9 nas syscalls e no escalonador
(pegos pelo `selftest` no QEMU, como "o prazo recomeça a cada volta", "o
timer só acorda o sleep" e "a saída do processo não fecha o socket"). Um
sobreviveu na primeira rodada: aceitar 1473 bytes no `socket_sendto`
parecia não mudar nada, porque a camada de baixo recusa com o mesmo erro. Mas
o envio recusado prendia uma porta efêmera antes de falhar. O teste agora
cobra que um envio recusado não deixe rastro.

## 10.10 O que ainda falta

- **TCP** (`SOCK_STREAM`): etapa 4e, com DNS e HTTP.
- **`poll`/`select`**: esperar vários fds ao mesmo tempo (o teclado e um
  socket, por exemplo). Hoje um programa interativo não consegue isso.
- **`getsockopt`**, `SO_REUSEADDR`, `SO_SNDTIMEO`: quando algo precisar.
- **ICMP "porta inalcançável"**: o Linux responde quando ninguém escuta, e
  um socket conectado recebe `ECONNREFUSED`. Aqui o datagrama só some.
- **Portas efêmeras aleatórias** (RFC 6056): o rodízio previsível facilita
  forjar respostas. Precisa vir antes do DNS (4e), que é o alvo clássico.
- **IPv6**: ganharia uma struct própria (`sockaddr_in6`), como no Unix.

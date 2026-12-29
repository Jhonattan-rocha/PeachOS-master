# Desenho: rede e repositórios remotos

> Status: **aceito** (2026-12-29); etapas 4a e 4b implementadas. A seção 4
> diz o que cada etapa implementa. O método é o do [gerenciador de
> pacotes](gerenciador-de-pacotes.md#1-como-decidir-portas-de-mão-única-e-de-mão-dupla):
> decidir agora só o que fica gravado fora do código.

## 1. Objetivo

`pkg update` e `pkg install` funcionando a partir de um repositório **na
rede** com a mesma segurança de um disco local: primeiro um servidor TFTP
(o do próprio QEMU), depois HTTP, com o repositório hospedado na nuvem como
os do Debian e do Ubuntu.

Um repositório do PeachOS já é só um diretório de arquivos estáticos
(`INDEX` + `*.pkg`, decisão D11). Por isso "repositório na nuvem" não exige
servidor especial: qualquer lugar que sirva arquivos serve, como um mirror do
Debian é só um servidor web com `dists/` e `pool/`.

## 2. Camadas

```
pkg  ──  source: "1:/REPO" · tftp://10.0.2.2/REPO · http://repo.exemplo.org/base
            │
libpeach    socket, sendto, recvfrom, connect, send, recv, close
            │ int 0x80
kernel      sockets (UDP; TCP depois)
            ├─ UDP · TCP · ICMP
            ├─ IPv4 (roteamento: mesma rede ou gateway) · ARP
            ├─ Ethernet
            └─ driver e1000 (PCI, DMA, IRQ)
```

O kernel conversa com a placa; os programas usam **sockets**. O DHCP fica no
kernel, porque a rede tem que estar configurada antes de qualquer programa
rodar.

## 3. Decisões de mão única

### R1 — Sockets no estilo BSD

Os programas usam `socket`, `bind`, `sendto`, `recvfrom`, `connect`, `send`,
`recv` e `close`, com os mesmos nomes e a mesma semântica do Unix, sobre
syscalls novas no fim da tabela (a regra da ABI v1: só acrescentar).

- **Por que BSD:** tudo o que for portado (Lua, um cliente HTTP, a `std` do
  Rust) já espera essa interface. Uma API "mais simples" própria do PeachOS
  teria de ser traduzida para sempre.
- Endereços na ABI: `struct peachos_sockaddr_in` com família, porta e
  endereço IPv4 **em ordem de rede**, como o `sockaddr_in` do Unix. IPv6
  ganha uma struct própria se vier.

**Fixado na etapa 4b** (`include/peachos/syscall.h` e
`include/peachos/socket.h`, acrescentados à ABI v1):

| Nº | Syscall | | Nº | Syscall |
|---:|---|---|---:|---|
| 35 | `SYS_SOCKET` | | 39 | `SYS_RECVFROM` |
| 36 | `SYS_BIND` | | 40 | `SYS_SETSOCKOPT` |
| 37 | `SYS_CONNECT` | | 41 | `SYS_GETSOCKNAME` |
| 38 | `SYS_SENDTO` | | 42 | `SYS_NETINFO` |

- **`send`, `recv`, `read`, `write` e `close` não são syscalls novas.**
  `send`/`recv` são `sendto`/`recvfrom` sem endereço, na libpeach (como na
  musl); `read`, `write` e `close` já existiam e passaram a aceitar sockets.
  Menos números para manter, e a mesma coisa que o Unix faz.
- **Valores e layouts do Linux i386.** `AF_INET = 2`, `SOCK_DGRAM = 2`,
  `SOL_SOCKET = 1`, `SO_BROADCAST = 6`, `SO_RCVTIMEO = 20`, `MSG_PEEK = 2`,
  `MSG_DONTWAIT = 0x40`; `sockaddr_in` com 16 bytes e `timeval` com 8.
  Algum valor tinha de ser escolhido, e estes não custam nada: código
  portado que grava os números funciona, e a camada de compatibilidade com o
  Linux ([etapa 7](compatibilidade.md)) repassa tudo sem traduzir.
- **Erros do PeachOS, no retorno.** Os códigos são os de `errno.h` (novos:
  28–38), não os do Linux, e voltam negativos no próprio retorno, como em
  toda a libpeach. A camada POSIX para código portado (etapa 5) converte em
  `-1` + `errno` num lugar só.
- **Opções:** `SO_BROADCAST` e `SO_RCVTIMEO`. Outras entram quando alguém
  precisar (`-ENOPROTOOPT` até lá; acrescentar não quebra ninguém).
- **Flags:** `MSG_PEEK` e `MSG_DONTWAIT`. Flag desconhecida é **recusada**
  (`-EINVARG`), não ignorada: assim, dar significado a ela depois não muda
  o comportamento de um programa que já existe.
- **`SYS_NETINFO`** (`struct peachos_netinfo`, 80 bytes): nome da
  interface (`eth0`), driver, MAC, link, a configuração do DHCP e os
  contadores de pacotes. É o que o `ifconfig` mostra e o que o cliente DNS
  da etapa 4e vai consultar.
- **Semântica do UDP do Unix:** porta efêmera automática (49152–65535),
  `connect` que filtra, um datagrama por leitura (o resto se perde),
  broadcast só com `SO_BROADCAST`, 1472 bytes no máximo (sem fragmentar). A
  lista completa e o porquê de cada item estão em
  [sockets](../conceitos/10-sockets.md#104-a-semântica-do-udp).

Fica de **mão dupla** (muda sem quebrar programas): o tamanho da fila de
cada socket (8 datagramas), o máximo de sockets (16), a ordem em que as
portas efêmeras são escolhidas.

### R2 — Origens remotas são URLs

No `ETC/PKG/REPOS`, `origin` passa a aceitar:

```
origin = tftp://10.0.2.2/REPO
origin = http://repo.exemplo.org/peachos/base
```

O que está atrás da URL tem **o mesmo layout** de um repositório local
(`INDEX`, `INDEX.SIG`, os `.pkg`). Mais de uma origem por repositório
(mirrors) entra depois como `mirror = ...`. O `REPOS` ignora chaves
desconhecidas, então isso não quebra ninguém.

### R3 — Repositório remoto só com índice assinado

Num disco local, o risco é baixo: quem mexe no disco já tem a máquina. Na
rede, qualquer um no caminho poderia trocar o `INDEX` (e com ele os SHA-256
dos pacotes). Por isso:

- `INDEX.SIG` ao lado do `INDEX`, em texto:
  `ed25519 <nome-da-chave> <assinatura em hex>`. O algoritmo vai no valor,
  como no `repo_checksum` (D11).
- As chaves públicas confiáveis ficam em `0:/ETC/PKG/KEYS/<nome>.pub`
  (texto, `ed25519 <hex>`), instaladas por um pacote, como o
  `debian-archive-keyring`.
- Uma seção do `REPOS` com `key = <nome>` exige assinatura válida dessa
  chave. **Origem remota sem `key` é recusada.** Origem local pode ter ou
  não.
- A chave **privada** nunca entra no repositório git: ela assina na máquina
  de quem publica (ou num segredo do CI).
- **TLS** (HTTPS) fica para depois, e não é ele que garante os pacotes: é a
  assinatura. O apt funcionou assim por décadas. O TLS acrescenta
  privacidade (quem vê a rede não sabe o que você instala).

### R4 — Repositório na nuvem = arquivos estáticos

O `mkrepo.py` gera o diretório, uma ferramenta de assinatura grava o
`INDEX.SIG`, e o resultado é publicado como está. **Onde** fica o
repositório oficial (GitHub Pages, Releases, um bucket) é decidido na hora
de publicar. Publicar é uma ação para fora do computador, então essa escolha
é do dono do projeto.

### R5 — Configuração de rede

DHCP por padrão (o QEMU entrega `10.0.2.15`, gateway `10.0.2.2`, DNS
`10.0.2.3`). Endereço fixo, se um dia fizer falta, vem num arquivo de
configuração. É de mão dupla.

### R6 — Loopback

`127.0.0.0/8` e o próprio IP são entregues localmente, sem passar pela placa,
e funcionam até sem placa (a interface `lo` do Linux).

- **Por que é de mão única:** programas passam a contar com isso (um
  servidor local, um teste que fala consigo mesmo). Tirar depois quebraria
  esses programas.
- **Por que agora, na 4b:** é o que permite testar os sockets dentro do
  PeachOS sem depender do computador em volta. O `selftest sockets` inteiro
  roda pelo `127.0.0.1`, com ou sem placa.
- `127.x.x.x` vindo do cabo é descartado (RFC 1122).

## 4. Etapas

| Etapa | Entrega | Decisões |
|---|---|---|
| **4a** | PCI; driver e1000; Ethernet, ARP, IPv4, ICMP (responde ping), UDP; DHCP no boot ✅ | R5 |
| **4b** | sockets UDP (syscalls, libpeach), loopback, `ifconfig`, programa `udp` ✅ | R1, R6 |
| **4c** | cliente TFTP; `origin = tftp://` no `pkg`; o QEMU serve o `build/repo` | R2 |
| **4d** | ed25519 (verificação em C, assinatura no build), `INDEX.SIG`, `KEYS/` | R3 |
| **4e** | TCP, DNS, cliente HTTP; `origin = http://` | R1, R2 |
| **4f** | repositório publicado na nuvem | R4 |

## 5. Como testar uma pilha de rede

- **No Linux, sem placa:** a pilha (ARP, IPv4, UDP, DHCP) não conhece o
  e1000. Ela fala com uma `struct net_device` com uma função `send`. O teste
  unitário usa um dispositivo falso que guarda os quadros enviados e injeta
  quadros montados à mão (uma oferta de DHCP, um pedido de ARP), sob ASan.
- **No QEMU, com tudo de verdade:** o QEMU grava todo o tráfego da placa
  num arquivo pcap (`-object filter-dump`). O teste de integração lê esse
  arquivo em Python e confere, com uma implementação independente, o que o
  PeachOS mandou: as mensagens do DHCP, o ARP e os checksums. O mesmo
  arquivo abre no Wireshark, para quem quiser ver os pacotes.

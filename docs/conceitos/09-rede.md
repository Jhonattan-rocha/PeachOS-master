# 9. Rede: da placa ao DHCP

> As decisões de longo prazo (sockets, origens remotas, assinatura) estão no
> [desenho da rede](../design/rede.md). Este documento explica a pilha do
> kernel (etapa 4a, com o loopback da 4b); o que os programas usam por cima
> dela está em [sockets](10-sockets.md).

```
  [ok] PCI: 6 dispositivo(s)
  [ok] rede: e1000 52:54:00:12:34:56 (PCI 00:03.0, IRQ 11)
  [ok] rede: 10.0.2.15/24, gateway 10.0.2.2 (52:55:0a:00:02:02), DNS 10.0.2.3 (DHCP)
```

## 9.1 As camadas

```
 net_receive(quadro)                       net_send_udp(porta, ip, porta, dados)
      │ Ethernet: é para o meu MAC?              │ UDP: cabeçalho + checksum
      ├─ 0x0806 → ARP (arp.c)                    │ IPv4: cabeçalho + checksum
      └─ 0x0800 → IPv4: checksum, é para mim?    │ rota: mesma rede ou gateway?
            ├─ 1  → ICMP: ping? responde         │ ARP: qual o MAC? (ou espera)
            └─ 17 → UDP → quem escuta a porta    │ Ethernet
                   └─ 68 → DHCP (dhcp.c)         ▼
                                           placa: send(quadro)
```

O código está em `src/net/`. A pilha (`net.c`, `arp.c`, `dhcp.c`) não conhece
a placa: fala com uma `struct net_device` que tem um MAC e uma função
`send`. O e1000 é uma `net_device`, e o teste unitário usa uma de mentira.

**Não há travas**: tudo roda com as interrupções desligadas, no tratador da
IRQ da placa, no do timer ou numa syscall (que também é interrupt gate).
Nunca há duas execuções da pilha ao mesmo tempo.

## 9.2 PCI: quem está no barramento (`src/drivers/pci.c`)

Cada dispositivo PCI tem 256 bytes de **espaço de configuração**: fabricante,
modelo, classe, os **BARs** (onde ficam os registradores dele) e a linha de
IRQ. Esse espaço é lido pelas portas `0xCF8` (endereço) e `0xCFC` (dado):

```
endereço = 1 << 31 | barramento << 16 | slot << 11 | função << 8 | deslocamento
```

O kernel percorre os 256 barramentos × 32 slots. Um slot vazio responde
`0xFFFF` como fabricante. O e1000 do QEMU é o fabricante `0x8086` (Intel),
modelo `0x100E` (82540EM), no slot 3. O BAR0 diz onde estão os registradores
dele na memória (MMIO), e a linha de IRQ, configurada pela BIOS, é a 11.

Antes de usar a placa, o kernel liga no registrador de comando o acesso por
memória e o **bus master**. Sem o bus master, a placa não pode fazer DMA.

## 9.3 O driver do e1000 (`src/net/e1000.c`)

Os registradores da placa aparecem como **memória** (MMIO, no endereço do
BAR0): ler o `0x0008` é perguntar o status, escrever no `0x3818` é avisar que
há quadro para enviar. Essas páginas são mapeadas **sem cache**
(`PAGING_CACHE_DISABLED`), senão a CPU poderia ler um valor velho.

A placa e a CPU conversam por dois **anéis de descritores** na RAM:

```
recepção (32 descritores)                      envio (8 descritores)
 ┌───┬───┬───┬───┬───┬───┐                      ┌───┬───┬───┬───┐
 │ 0 │ 1 │ 2 │ 3 │ … │31 │                      │ 0 │ 1 │ 2 │ … │
 └───┴───┴───┴───┴───┴───┘                      └───┴───┴───┴───┘
   ▲ RDH: a placa grava aqui    ▲ RDT: a CPU       ▲ TDH: a placa   ▲ TDT: a CPU
                                  devolve aqui        envia daqui      avança aqui
```

- **Recepção**: a CPU deixa buffers vazios de 2 KiB. A placa grava cada
  quadro que chega num deles **por DMA** (sem a CPU), marca o descritor como
  pronto (bit `DD`) e gera a IRQ 11. O tratador processa os descritores
  prontos, entrega cada quadro à pilha e devolve o buffer movendo o `RDT`.
- **Envio**: a CPU copia o quadro para um buffer, preenche o descritor (com
  `EOP`: fim do quadro, `IFCS`: a placa calcula o CRC, `RS`: avise quando
  enviar) e avança o `TDT`. A placa lê por DMA e transmite.

DMA usa endereço **físico**. O heap do kernel é mapeado em identidade
(virtual = físico), então os ponteiros do `kzalloc` servem direto. O MAC vem
da EEPROM da placa (registrador `EERD`).

**O link.** Depois do reset a placa renegocia com o outro lado. A pilha só
começa o DHCP quando o bit `STATUS.LU` (link de pé) está ligado, e a
interrupção `LSC` avisa quando ele muda.

## 9.4 Ethernet e ARP

Um quadro Ethernet tem o MAC de destino, o de origem, o tipo (`0x0800` IPv4,
`0x0806` ARP) e os dados. A placa entrega tudo o que vê. A pilha descarta o
que não é para o nosso MAC nem para o broadcast (`ff:ff:ff:ff:ff:ff`).

O IP diz **para quem** vai o pacote; o Ethernet só entrega para um **MAC**. O
**ARP** liga os dois: "quem tem 10.0.2.2? Responda para 10.0.2.15".

- **Cache**: os últimos 16 IP → MAC aprendidos, de respostas e também de
  pedidos (quem pergunta por nós diz o próprio MAC).
- **Pendentes**: um pacote para um IP sem MAC conhecido fica guardado, sai um
  pedido de ARP, e o pacote é enviado quando a resposta chega. Sem resposta
  em 3 s, é descartado (quem enviou tenta de novo).
- O PeachOS **responde** pedidos de ARP pelo próprio IP.

## 9.5 IPv4, ICMP e UDP

- **Rota**: destino na mesma rede (`destino & máscara == meu_ip & máscara`)
  vai direto; fora dela, pelo **gateway**. Por isso um pacote para
  `8.8.8.8` sai com o MAC do `10.0.2.2`.
- **Checksum** (RFC 1071): soma de palavras de 16 bits em complemento de um,
  com o vai-um "dando a volta". Num cabeçalho certo, a soma com o próprio
  checksum dá `0xFFFF`. O do UDP cobre também um **pseudo-cabeçalho** com os
  endereços IP, para um pacote entregue no endereço errado não passar como
  certo.
- **Fragmentos** são descartados: quem fala com o PeachOS manda pacotes que
  cabem num quadro (até 1500 bytes de IP).
- **ICMP**: o PeachOS responde **ping** (eco) endereçado a ele.
- **UDP**: o datagrama vai para quem registrou a porta (`net_udp_bind`,
  com um ponteiro de contexto): o DHCP (porta 68) e cada socket com porta
  ([sockets](10-sockets.md)). O tratador recebe também o IP de destino,
  que o socket usa para filtrar.
- **Loopback**: o que vai para `127.0.0.0/8` ou para o nosso próprio IP não
  sai pela placa; volta para a entrada do IPv4 (funciona até sem placa).
  `127.x.x.x` vindo do cabo é descartado: só pode ser falsificado.

## 9.6 DHCP: como a máquina descobre o próprio endereço

```
PeachOS                                       servidor (o QEMU, 10.0.2.2)
DISCOVER  0.0.0.0 → 255.255.255.255   ─────►  "alguém me dá um endereço?"
                                      ◄─────  OFFER  "pode usar 10.0.2.15"
REQUEST   0.0.0.0 → 255.255.255.255   ─────►  "quero o 10.0.2.15 do 10.0.2.2"
                                      ◄─────  ACK    "é seu por 1 dia; máscara,
                                                      gateway 10.0.2.2, DNS 10.0.2.3"
```

- Tudo vai por **broadcast**, porque ainda não temos endereço.
- O **xid** (número da transação) liga as respostas ao pedido. Respostas com
  outro xid, outro MAC ou outro tipo são ignoradas. Um **NAK** recomeça do
  zero.
- Sem resposta, repete esperando **1, 2, 4, 8, 8... s** (o teste de
  integração mede esses intervalos no tráfego gravado).
- O boot espera até 3 s, dormindo em `sti; hlt` (a CPU parada até a próxima
  interrupção). Sem resposta, avisa e segue; quando o DHCP conseguir, o
  kernel avisa no console.
- Ainda não renova o empréstimo (o QEMU empresta por um dia).

## 9.7 Vendo os pacotes

O QEMU grava todo quadro da placa num pcap:

```sh
./peach make run PCAP=build/rede.pcap   # e depois abra no Wireshark
```

Os testes de integração fazem o mesmo e leem o arquivo em Python
(`tests/integration/pcap.py`), conferindo os checksums com uma implementação
própria.

**Um achado ao olhar o tráfego.** No pcap, o primeiro `OFFER` do servidor
chega no mesmo milissegundo do `DISCOVER`, mas o PeachOS só responde 1 s
depois. A suspeita inicial (o link ainda subindo) estava errada. Prints de
depuração mostraram que o quadro nem entra na placa: o e1000 **emulado pelo
QEMU** segura a recepção por cerca de 1 s depois que o driver liga o
receptor (`RCTL`). Mudando o intervalo de retransmissão para 300 ms, a
entrega continuou em ~1000 ms. Numa placa de verdade isso não acontece. É
por isso que o DHCP leva ~1 s no QEMU.

A IRQ 11 é a primeira do PIC **escravo** usada pelo PeachOS. Ela chega à CPU
pela cascata (a IRQ 2 do mestre), que o `pic_init` já deixa liberada (veja
[interrupções](03-interrupcoes.md#35-o-pic-8259-srcdriverspicc)).

## 9.8 Testes

| Onde | O que |
|---|---|
| `tests/unit/test_net.c` | a pilha sobre uma placa de mentira: o DISCOVER byte a byte, a troca completa, xid errado, quadro corrompido, NAK, espera pelo link, retransmissão, ARP (pedido, resposta, pendente, expiração), ping, quadros que devem ser ignorados (outro MAC, outro IP, cortados, fragmentos, checksum errado, UDP maior que o pacote) |
| `rede_dhcp_e_arp` | o boot no QEMU com o tráfego gravado: a troca de DHCP, o ARP do gateway, todos os checksums |
| `rede_sem_servidor_dhcp` | placa num hub sem ninguém: o aviso no boot e os intervalos de 1, 2 e 4 s |
| `sem_placa_de_rede` | `-nic none`: o aviso, e o resto funciona (inclusive o loopback) |

Mutação: 19 mutantes da pilha (checksum, filtros, rota, DHCP, ARP), todos
pegos pelo teste unitário. Os testes do que a 4b acrescentou (loopback,
contadores, origem explícita) e os mutantes dela estão em
[sockets](10-sockets.md#109-testes).

# Desenho: rede e repositórios remotos

> Status: **aceito** (2026-12-29); etapa 4a implementada. A seção 4 diz o
> que cada etapa implementa. O método é o do [gerenciador de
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
- Os números das syscalls e as structs são fixados na etapa 4b, a primeira
  que precisa deles.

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

## 4. Etapas

| Etapa | Entrega | Decisões |
|---|---|---|
| **4a** | PCI; driver e1000; Ethernet, ARP, IPv4, ICMP (responde ping), UDP; DHCP no boot ✅ | R5 |
| **4b** | sockets UDP (syscalls, libpeach) | R1 |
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

# Roadmap

O objetivo de médio prazo é um **gerenciador de pacotes** funcionando: `pkg
install editor` buscando, verificando e instalando um programa. Chegar lá
exige que o kernel fique robusto em memória, arquivos, processos e, no fim,
rede. Cada etapa entrega algo usável e vem com testes (veja
[DESENVOLVIMENTO.md](DESENVOLVIMENTO.md)).

Legenda: ✅ feito · 🚧 em andamento · ⬜ a fazer

## Etapa 1 — Fundamentos da userland

O `pkg` vai ler manifestos e índices de texto, montar listas e copiar
arquivos. Hoje cada `malloc` custa uma syscall e uma página de 4 KiB, com
limite de 256 alocações por processo: um índice de pacotes estouraria isso.

- ✅ **Heap de usuário de verdade**: syscall `sbrk` e um `malloc`/`free`/
  `realloc`/`calloc` na libpeach com lista livre e junção de blocos vizinhos.
- ✅ **Arquivos com buffer**: `FILE*`, `fopen`, `fgets`, `fread`, `fwrite`,
  `fprintf`; mais funções de string (`strdup`, `strstr`, `strtol`...).
- ✅ **`mv` e `cp`**: syscall `rename` no FAT16 (inclusive mover diretórios,
  atualizando o `..`) e cópia de arquivos no shell; `rm` de arquivo aberto
  é recusado.
- ✅ **Shell confortável**: histórico com ↑/↓, edição com ←/→, Home, End e
  Delete; sequências ANSI no terminal (também dão cores).

**Etapa 1 concluída.**

## Etapa 2 — Pacotes locais

O desenho completo, com as decisões que precisam valer por muito tempo
(formato, versões, banco, ABI), está em
[design/gerenciador-de-pacotes.md](design/gerenciador-de-pacotes.md).

- ✅ **2a — ABI v1 congelada**: nomes, caminhos e argumentos de 256 bytes,
  `PEACHOS_ABI_VERSION`, `SYS_UNAME`. Daqui em diante, só mudanças aditivas.
- ✅ **2b — Nomes longos (VFAT) no FAT16**: ler e criar nomes além do 8.3
  (espaços, caixa mista, UTF-8), com apelido 8.3 e checksum; `mkdir`,
  `rename` e `rm` cuidam das entradas LFN.
- ✅ **2c — `libpkg`**: manifesto `.PKGINFO`, comparação de versões, leitor de
  tar, SHA-256 e banco de instalados, compilando para o PeachOS e para o
  Linux (testes no host). Comando `pkg info|verify|list|vercmp` e
  `tools/mkpkg.py`. Formatos em [08-pacotes](conceitos/08-pacotes.md).
- ✅ **2d — Imagem montada pelo `pkg --root`**: cada programa tem uma receita
  (`programs/NOME/package.info`) e vira pacote, o sistema base também
  (`packages/base`), e o `pkg` compilado para o Linux instala tudo numa raiz
  que vira o disco (`tools/mkroot.py`). Desde o primeiro boot o banco sabe de
  quem é cada arquivo.
- ✅ **2e — `pkg` no PeachOS**: `install`, `remove`, `list`, `info`, `files`,
  `owns`, `check`, `verify`; dependências (inclusive por `provide`),
  conflitos, pacotes essenciais, configuração modificada guardada como
  `.pkgsave` e **transações com diário**: uma queda de energia em qualquer
  ponto deixa o pacote inteiro ou ausente, nunca pela metade.

**Etapa 2 concluída.**

## Etapa 3 — Repositório

- ✅ **Segundo disco**: detecção dos discos ATA nas 4 posições IDE
  (`IDENTIFY`, mestre/escravo, CD-ROMs ignorados), numerados `0:/`, `1:/`...;
  cache de setores por disco; limites conferidos; comando `disks`
  (`SYS_DISKINFO`). O `./peach run` liga o `build/disk1.img` como `1:/`, por
  enquanto com uma cópia dos pacotes em `1:/PKGS`.
- ✅ **Índice** (`1:/REPO/INDEX`, decisão D11) com o `.PKGINFO` e o SHA-256
  de cada pacote; `ETC/PKG/REPOS`; `pkg update`, `pkg install NOME` (plano
  com as dependências primeiro, conferido inteiro antes de baixar),
  `pkg search`; o primeiro pacote só do repositório (`frase`, que depende
  de `frase-dados`).
- ✅ **`pkg upgrade`**: troca a versão instalada numa transação só (com
  diário), com a regra de configuração do pacman (`.pkgnew`), recusando o
  que quebraria um instalado; pelos repositórios, o plano mistura
  atualizações e dependências novas e é conferido pelo estado final.
- ✅ **Diário de transações** (adiantado para a 2e).
- ⬜ **Assinatura** do índice (ed25519).

## Etapa 4 — Rede

O desenho, com as decisões que ficam (sockets, origens remotas, assinatura,
repositório na nuvem), está em [design/rede.md](design/rede.md).

- ✅ **4a — A placa e o IP**: PCI; driver do e1000 (anéis de descritores,
  DMA, IRQ); Ethernet, ARP, IPv4, ICMP (responde ping), UDP; DHCP no boot.
  Veja [rede](conceitos/09-rede.md).
- ✅ **4b — Sockets UDP**: syscalls 35–42 (`socket`, `bind`, `connect`,
  `sendto`, `recvfrom`, `setsockopt`, `getsockname`, `netinfo`) com os
  valores do Linux; `read`/`write`/`close` em sockets; prazo
  (`SO_RCVTIMEO`); loopback (R6); `ifconfig` e o programa `udp`. Veja
  [sockets](conceitos/10-sockets.md).
- ⬜ **Depois da 4b**: `poll`/`select` (esperar o teclado e um socket ao
  mesmo tempo); portas efêmeras aleatórias antes do DNS; ICMP "porta
  inalcançável".
- ⬜ **4c — TFTP**: `origin = tftp://10.0.2.2/REPO`; o QEMU serve o
  `build/repo` com o servidor TFTP dele.
- ⬜ **4d — Índice assinado**: ed25519, `INDEX.SIG`, `ETC/PKG/KEYS`
  (decisão R3). Obrigatório antes de qualquer repositório remoto.
- ⬜ **4e — TCP, DNS e HTTP**: `origin = http://...`.
- ⬜ **4f — Repositório na nuvem**: os arquivos estáticos publicados (onde,
  decide o dono do projeto).

## Etapa 5 — Rodar software de verdade

Instalar uma aplicação complexa exige, além da rede, que ela **rode**:
programas do Linux não rodam aqui (as syscalls são outras), então cada
programa precisa ser portado e compilado para o PeachOS.

- ✅ **Estado da FPU/SSE na troca de tarefa** (`fxsave`/`fxrstor`): cada
  processo tem os seus registradores x87/SSE, trocados só quando muda o
  dono, e começa com um estado limpo. CPU sem FXSAVE: ponto flutuante
  desligado com aviso. Veja [processos](conceitos/04-processos.md#45-ponto-flutuante-os-registradores-que-o-iretd-não-troca).
- ⬜ **Relógio**: `time`/`gettimeofday` (o RTC já existe no kernel).
- ⬜ **`fork`/`exec`/`waitpid`, pipes (`|`) e sinais** (`kill` com sinal,
  `SIGINT` em vez de matar direto).
- ⬜ **`termios`**: modos do terminal (canônico/cru, eco), para editores.
- ⬜ **`mmap`** de memória anônima.
- ⬜ **libc de verdade**: portar newlib (ou musl) sobre as syscalls do
  PeachOS e montar um `i686-peachos-gcc` no Docker.
- ⬜ **Primeiros portes**: um interpretador (Lua), um editor de texto.
- ⬜ (longo prazo) **TCP + HTTP** com índice assinado para baixar da
  internet; TLS depois.

## Etapa 6 — Outras linguagens

O C continua sendo a língua do kernel e da libpeach, mas nada impede
programas em outras linguagens: tudo o que eles precisam é falar a ABI
congelada (`include/peachos/`), e viram pacotes como qualquer outro.

- ⬜ **C++ sem runtime**: o `crt0` chamar os construtores globais
  (`.init_array`) e `operator new`/`delete` sobre o `malloc`; sem exceções
  nem RTTI no começo.
- ⬜ **Rust `no_std` na userland**: um *target* i686 próprio (JSON, com o
  `programs/user.ld`), `-Zbuild-std=core,alloc` (Rust *nightly* no Docker),
  um crate `peachos-sys` com as syscalls via `extern "C"` gerado da ABI,
  `#[global_allocator]` sobre o `malloc` e `panic_handler` que chama `exit`.
  Já dá `Vec`, `String`, `Box` e o *borrow checker*.
  Os *targets* i686 do Rust usam SSE2 até para copiar structs; o kernel já
  troca o estado do SSE entre processos (etapa 5).
- ⬜ **Rust com `std`**: implementar a camada `std::sys` para o PeachOS,
  como o Redox fez. Depende do POSIX da etapa 5 (processos, pipes, tempo).
- ⬜ (avaliar) **Rust no kernel**, no estilo do Rust for Linux: uma
  `staticlib` `no_std` ligada ao kernel, começando pelo código que lê dados
  não confiáveis (carregador ELF, FAT, pilha de rede).

## Etapa 7 — Compatibilidade com o Linux ("dobrar a meta")

Rodar binários do Linux sem recompilar, como o Linuxulator do FreeBSD e o
WSL1. A análise, com os outros caminhos (portar e converter), está em
[design/compatibilidade.md](design/compatibilidade.md).

- ⬜ Um sistema de arquivos com links simbólicos, dono e permissões (ext2).
- ⬜ A tabela de syscalls do Linux i386 para ELFs do Linux.
- ⬜ **Marco:** o `busybox` estático do Alpine rodando sem modificação.
- ⬜ Carregador dinâmico (`PT_INTERP`) e a musl do Alpine: os pacotes do
  Alpine.

## Robustez do kernel (ao longo do caminho)

- ⬜ Alocador de tamanhos variáveis para `kmalloc` pequenos (hoje cada
  alocação gasta pelo menos 4 KiB).
- ⬜ Rolagem para trás (Shift+PgUp) no terminal.
- ⬜ Redirecionamento para programas externos (`hello > saida.txt`): herdar
  descritores em `SYS_SYSTEM`.
- ⬜ `waitpid` para o shell recolher o código de saída de processos em
  segundo plano.
- ⬜ Threads, `fork`/`exec`, *copy-on-write*.
- ⬜ ATA com DMA e IRQ, mouse, modo gráfico VESA.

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
- ⬜ **2d — `mkpkg.py` e imagem montada pelo `pkg --root`**: o sistema base
  vira pacote desde o primeiro boot.
- ⬜ **2e — `pkg` no PeachOS**: `install ARQUIVO`, `remove`, `list`, `info`,
  `files`, `owns`, `verify`.

## Etapa 3 — Repositório

- ⬜ **Segundo disco**: detecção dos discos ATA (`IDENTIFY`, mestre/escravo),
  montado como `1:/`. O QEMU recebe um disco extra com o repositório.
- ⬜ **Índice** com versões, dependências e SHA-256 de cada pacote;
  `pkg update`, `pkg install NOME`, `pkg upgrade`, resolução de dependências.
- ⬜ **Diário de transações**: o `pkg` desfaz ou completa uma instalação
  interrompida por queda de energia.
- ⬜ **Assinatura** do índice (ed25519).

## Etapa 4 — Rede

- ⬜ **PCI**: enumerar dispositivos.
- ⬜ **Driver de rede** (e1000, a placa padrão do QEMU).
- ⬜ **Ethernet, ARP, IPv4, UDP, DHCP**.
- ⬜ **TFTP**: o QEMU já traz um servidor TFTP (`-netdev user,tftp=...`), então
  `pkg update` baixa o repositório do host.
- ⬜ (futuro) **TCP + HTTP**.

## Etapa 5 — Rodar software de verdade

Instalar uma aplicação complexa exige, além da rede, que ela **rode**:
programas do Linux não rodam aqui (as syscalls são outras), então cada
programa precisa ser portado e compilado para o PeachOS.

- ⬜ **Estado da FPU/SSE na troca de tarefa** (`fxsave`/`fxrstor`): hoje o
  kernel não salva os registradores de ponto flutuante; o primeiro programa
  com `float` corromperia os outros. Pequeno e urgente antes de portar
  qualquer coisa.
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

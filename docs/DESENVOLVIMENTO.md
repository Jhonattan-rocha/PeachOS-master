# Guia de desenvolvimento

## Ambiente

Só é preciso ter **Docker** e **bash**. A toolchain inteira (cross-compiler
`i686-elf-gcc` 14.2, `binutils` 2.43, `nasm`, `qemu`, `mtools`, `dosfstools`,
`gdb` e `gcc-multilib`) vive na imagem `peachos-dev`, definida em
`docker/Dockerfile`. Nada é instalado no seu sistema.

A primeira execução de `./peach` constrói a imagem (cerca de 10 minutos para
compilar o GCC). Depois disso, tudo é imediato.

```sh
./peach build        # compila tudo → build/os.img
./peach run          # roda com a tela VGA no terminal
./peach serial       # roda só com o console serial (bom para copiar/colar)
./peach vnc          # roda com a tela num VNC em localhost:5900
./peach debug        # GDB + QEMU pausado (tela no VNC)
./peach test         # todos os testes
./peach shell        # bash dentro do container
./peach make <alvo>  # qualquer alvo do Makefile
```

Os arquivos gerados ficam em `build/`, com o seu usuário como dono (o
container roda com o seu UID).

## Como a imagem é montada

```
programs/NOME/*.c ──► build/programs/NOME.elf ──► build/strip/NOME.elf ─┐
programs/NOME/package.info ─────────────────────────────────────────────┤ mkpkg.py
packages/base/ (package.info + files/) ─────────────────────────────────┴──► build/pkgs/*.pkg
                                                                                 │
programs/pkg/ (compilado para o Linux) ──► build/host/pkg                        │
                                               │ mkroot.py: pkg --root build/root install ...
                                               ▼                                 │
                                         build/root/  ◄──────────────────────────┘
                                               │ mkimage.py: mkfs.fat + bootloader + kernel + mtools
                                               ▼
                                         build/os.img          (0:/)

build/pkgs/*.pkg (todos) ──► mkrepo.py ──► build/repo ──► mkimage.py --label DADOS
                                                              ──► build/disk1.img  (1:/REPO)
```

O disco não recebe uma cópia "na mão" dos programas: ele é o resultado de
**instalar os pacotes** do `IMAGE_SET` (Makefile) com o mesmo código do
`pkg` que roda no PeachOS. Todos os pacotes, inclusive os que não vêm
instalados, vão para o repositório do disco 1. Para o PeachOS ganhar um
programa novo, basta criar `programs/NOME/` com o código e o
`package.info` (veja [programas](conceitos/07-programas.md)).

## Estrutura do repositório

```
docker/Dockerfile        toolchain reprodutível (tarballs verificados por SHA-256)
peach                    CLI de desenvolvimento
Makefile                 build do kernel, programas e imagem (roda no container)

src/                     kernel
  boot/boot.asm          bootloader (setor 0)
  kernel.asm, kernel.c   entrada e inicialização
  config.h, status.h     constantes, mapa de memória, códigos de retorno
  cpu/                   CPUID, CR0/CR4, FPU/SSE por processo
  console/               saída de texto (tela + serial)
  video/                 terminal VGA
  drivers/               PIC, PIT, serial, RTC, energia, PCI
  gdt/ idt/              tabelas de descritores e interrupções
  memory/                heap e paginação
  task/                  tarefas, processos, escalonador, uaccess
  isr80h/                chamadas de sistema
  fs/                    VFS, path parser, FAT16
  disk/                  ATA PIO (ata.c: os 4 discos IDE) + tabela de discos e cache
  net/                   rede: e1000.c (driver), net.c (Ethernet, IPv4, ICMP, UDP,
                         loopback), arp.c, dhcp.c, socket.c (sockets UDP)
  keyboard/              teclado PS/2
  loader/                carregador ELF

include/peachos/         ABI compartilhada kernel ↔ programas (syscalls, erros, structs)
lib/                     código C sem dependências, usado no kernel E nos programas
programs/                userland: cada pasta (menos stdlib) é um programa
  stdlib/                libpeach (crt0, stubs de syscall, stdio, stdlib, string)
  shell/ hello/ blank/ crash/ selftest/
  pkg/                   gerenciador de pacotes (lib/ = libpkg; host/ = só Linux)
  */package.info         receita do pacote de cada programa
  user.ld                linker script dos programas
packages/NOME/           pacotes sem código (receita + files/): base, frase-dados
tools/                   mkpkg.py (pacotes), mkrepo.py (repositório),
                         mkroot.py (raiz do disco via pkg),
                         mkimage.py (imagens de disco), gdbinit
tests/unit/              testes de host (ASan/UBSan)
tests/integration/       testes no QEMU via serial
docs/                    esta documentação
```

## Testes

| Suíte | Comando | O que faz | Tempo |
|---|---|---|---|
| unitários | `./peach test-unit` | compila partes do kernel e a libpkg no host (32 bits, ASan + UBSan) e testa heap, strings, printf, caminhos, ELF, FAT16 (verificado por `fsck.fat` e `mtools`) e o gerenciador de pacotes, inclusive quedas de energia em cada passo de uma instalação | ~15 s |
| integração | `./peach test-int` | boota o sistema no QEMU, digita comandos pela serial e confere as respostas | ~15 s |

Filtrar testes de integração: `./peach make test-integration` roda todos; para
um só, use `./peach shell` e depois
`python3 tests/integration/run.py -k crash`.

**Todo bug corrigido ganha um teste** que falharia sem a correção, citando o
ID do bug (`/* M02: ... */`). Toda funcionalidade nova ganha pelo menos um
teste de integração.

O GitHub Actions (`.github/workflows/ci.yml`) roda build + todos os testes a
cada push, na mesma imagem Docker.

## Depuração

- **GDB**: `./peach debug` para em `kernel_main`. Comandos úteis:
  `break interrupt_handler`, `info registers`, `x/8xw $esp`, `bt`.
  Programas: `add-symbol-file build/programs/shell.elf`.
- **Serial**: toda saída do kernel também vai para a COM1. Com `./peach run`,
  ela fica em `build/serial.log`, útil quando a tela trava.
- **QEMU**: `./peach make run QEMU_EXTRA="-d int,cpu_reset -D build/qemu.log"`
  registra cada interrupção e reset; é o que resolve *triple faults*.
- **Rede**: `./peach make run PCAP=build/rede.pcap` grava todo quadro da placa
  num pcap, que abre no Wireshark (veja [rede](conceitos/09-rede.md#97-vendo-os-pacotes)).
  Para conversar com o PeachOS por UDP: o que ele manda para `10.0.2.2:PORTA`
  chega em `127.0.0.1:PORTA` no host (dentro do container, se o QEMU roda
  lá); o caminho inverso pede `hostfwd` (veja
  [sockets](conceitos/10-sockets.md#108-usando)).
- **`panic`** mostra a mensagem e encerra o QEMU com código 3 (via
  `isa-debug-exit`), então os testes detectam na hora.

## Padrões de código

### Linguagem e estilo

- C11 (`-std=gnu11`), compilado com `-Wall -Wextra -Werror -Wshadow
  -Wstrict-prototypes -Wmissing-prototypes -Wwrite-strings -Wvla` e `-O2`.
  **Nenhum aviso** é aceito.
- Chaves em linha própria (estilo do curso), 4 espaços, sem tabs.
- Nomes em inglês, no estilo do curso (`modulo_acao`: `vfs_open`,
  `task_block`); comentários e documentação em **português**.
- Funções internas de um arquivo são `static`. Toda função pública tem
  protótipo no `.h`, com comentário `/** ... */` dizendo o que faz, o que
  devolve e quem é dono da memória.
- Mensagens que aparecem na tela do PeachOS ficam **sem acentos**: a fonte
  VGA é CP437, não UTF-8 (`"diretório"` aparece como `diret├│rio`).

### Erros

- Sucesso devolve `0` (ou um valor útil `>= 0`); erro devolve o código
  **negado**: `return -ENOENT;`. Os códigos estão em
  `include/peachos/errno.h`.
- Funções que devolvem ponteiro sinalizam erro com `ERROR(-codigo)`, que o
  chamador testa com `ISERR(ptr)` e converte com `ERROR_I(ptr)`.
- Nunca ignore um retorno de erro em silêncio.

### Memória — regras que evitam outro bug do `mkdir`

1. **Quem aloca, libera.** Uma função nunca devolve ponteiro para dentro de
   uma estrutura de outro dono. Se precisar, devolva uma cópia.
2. `kfree` só aceita o ponteiro exato que `kmalloc` devolveu. Qualquer outra
   coisa é `panic` (de propósito).
3. **Nada de recursão** com buffers na pilha do kernel (16 KiB). Use laços.
4. Buffers grandes não vão na pilha do kernel; use `kmalloc`.

### Memória do usuário

- Argumentos de syscall **só** via `SYSCALL_ARG`.
- Ponteiros vindos do usuário **só** via `copy_from_user`, `copy_to_user` e
  `strncpy_from_user`. Nunca desreferencie um ponteiro do usuário.
- Veja [syscalls](conceitos/05-syscalls.md).

### ABI

`include/peachos/` é o contrato entre o kernel e os programas. Números de
syscall e códigos de erro **nunca** mudam de valor: acrescente no fim.

## Commits

- Mensagem em português, no imperativo, com prefixo de área: `kernel:`,
  `fs:`, `shell:`, `build:`, `test:`, `docs:`.
- Corpo explicando o **porquê**, citando os IDs de `docs/bugs/ANALISE.md`
  quando corrigir algum.
- Antes de commitar: `./peach build && ./peach test`.

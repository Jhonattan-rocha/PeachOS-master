# PeachOS

Um sistema operacional de 32 bits para x86, escrito do zero em C e assembly:
bootloader próprio, kernel multitarefa preemptivo com proteção de memória,
sistema de arquivos FAT16 com leitura e escrita, e um shell.

Começou acompanhando o curso
[*Developing a Multithreaded Kernel From Scratch*](https://dragonzap.com/course/developing-a-multithreaded-kernel-from-scratch)
e foi revitalizado: bugs corrigidos, subsistemas reescritos, testes
automatizados e documentação em português explicando cada conceito.

```
PeachOS 2.0.0
  [ok] GDT, TSS, IDT e PIC
  [ok] heap do kernel: 100 MiB
  [ok] timer (PIT) a 100 Hz
  [ok] disco 0: FAT16
  [ok] paginacao
  [ok] teclado e serial (COM1)

Bem-vindo ao PeachOS! Digite 'help' para ver os comandos.

0:/> mkdir PROJETOS
0:/> cd PROJETOS
0:/PROJETOS> echo meu primeiro arquivo > nota.txt
0:/PROJETOS> cat nota.txt
meu primeiro arquivo
0:/PROJETOS> hello a b
Ola do PeachOS! Sou o processo 1.
Recebi 3 argumento(s):
  argv[0] = "hello"
  argv[1] = "a"
  argv[2] = "b"
[hello terminou com codigo 2]
0:/PROJETOS> crash null
crash: provocando 'null'...

[kernel] processo '0:/BIN/crash.elf' (pid 1) encerrado: Page fault em EIP=0040004b (endereco 00000000)
[crash terminou com codigo 142]
0:/PROJETOS>
```

## Começando

Só é preciso **Docker** e **bash**. Toda a toolchain (cross-compiler
`i686-elf-gcc`, `nasm`, `qemu`, `mtools`, `gdb`...) fica numa imagem Docker e
nada é instalado no seu sistema.

```sh
./peach build     # na primeira vez constrói a imagem Docker (~10 min, compila o GCC)
./peach run       # roda o sistema com a tela no terminal
```

No PeachOS, digite `help`. Para sair, `poweroff`.

| Comando | Para quê |
|---|---|
| `./peach build` | compila kernel, programas e a imagem de disco `build/os.img` |
| `./peach run` / `serial` / `vnc` | executa com a tela no terminal, só a serial, ou num VNC (`localhost:5900`) |
| `./peach test` | testes unitários (ASan/UBSan) e de integração (QEMU) |
| `./peach debug` | QEMU pausado + GDB com os símbolos do kernel |
| `./peach shell` | bash dentro do container |

## O que o sistema faz

- **Boot**: bootloader próprio em modo real → modo protegido, kernel lido do
  disco por ATA PIO.
- **Memória**: paginação com proteção usuário/supervisor (um programa não lê
  o kernel nem outro processo), heap do kernel que recusa ponteiros
  inválidos, tabelas de página compartilhadas entre processos.
- **Processos**: até 16, escalonador *round-robin* preemptivo a 100 Hz,
  bloqueio em teclado/sleep/filho, CPU em `hlt` quando ociosa, primeiro e
  segundo plano, `Ctrl+C`, `kill`, códigos de saída. Cada processo tem os
  seus registradores de ponto flutuante (x87 e SSE). Um programa que falha
  morre sozinho, com a causa explicada.
- **Discos**: detecção dos discos ATA nas quatro posições IDE (o `./peach
  run` liga dois: `0:/` e `1:/`), cache de setores, limites conferidos.
- **Rede**: PCI, driver do e1000, Ethernet, ARP, IPv4, ICMP (responde ping),
  UDP e DHCP: o sistema pega endereço sozinho no boot. Os programas usam
  **sockets UDP** com a interface do Unix (`socket`, `bind`, `sendto`,
  `recvfrom`, `connect`, prazo com `SO_RCVTIMEO`), e o `127.0.0.1` funciona.
  `ifconfig` mostra a placa; `udp` envia e recebe datagramas.
- **Arquivos**: VFS + FAT16 com nomes longos (VFAT, UTF-8), leitura,
  escrita, `append`, `mkdir`, `rm` e `mv` em qualquer nível, diretório atual
  e caminhos relativos, datas pelo relógio CMOS. O resultado passa no
  `fsck.fat` do Linux.
- **Dispositivos**: terminal VGA com rolagem, teclado PS/2, porta serial
  (espelho da tela e entrada de teclado), timer, desligar/reiniciar.
- **Userland**: libpeach (API estilo POSIX, `malloc` com heap próprio,
  `FILE*` com buffer, `printf`), shell com histórico e edição de linha,
  cores ANSI, `mv`/`cp`, redirecionamento `>`/`>>` e `&`, e os programas
  `hello`, `blank`, `crash`, `udp` e `selftest`.
- **Pacotes**: tudo no disco é instalado pelo `pkg`, até o sistema base.
  Um repositório no segundo disco (`pkg update`, `pkg install frase`
  instala o programa e a dependência dele, `pkg upgrade` atualiza tudo,
  inclusive o próprio `pkg`), `remove`/`list`/`search`/
  `info`/`files`/`owns`/`check`, conflitos, pacotes essenciais, SHA-256 de
  cada pacote e de cada arquivo, e um diário de transações: uma queda de
  energia no meio de uma instalação deixa o pacote inteiro ou ausente, nunca
  pela metade. O mesmo código C roda no PeachOS e no Linux, onde monta a
  imagem de disco.

## Documentação

Tudo em [`docs/`](docs/README.md):

- **Conceitos**: [boot](docs/conceitos/01-boot.md),
  [memória](docs/conceitos/02-memoria.md),
  [interrupções](docs/conceitos/03-interrupcoes.md),
  [processos](docs/conceitos/04-processos.md),
  [**syscalls**](docs/conceitos/05-syscalls.md),
  [sistema de arquivos](docs/conceitos/06-sistema-de-arquivos.md),
  [programas](docs/conceitos/07-programas.md),
  [pacotes](docs/conceitos/08-pacotes.md),
  [rede](docs/conceitos/09-rede.md),
  [sockets](docs/conceitos/10-sockets.md).
- **Desenhos e história**: as decisões de longo prazo
  ([pacotes](docs/design/gerenciador-de-pacotes.md),
  [rede](docs/design/rede.md),
  [outros formatos](docs/design/compatibilidade.md)) e o
  [histórico](docs/HISTORICO.md) de cada etapa.
- **Bugs**: [a saga do `mkdir`](docs/bugs/saga-do-mkdir.md) e a
  [análise completa do código original](docs/bugs/ANALISE.md) (47 problemas,
  todos corrigidos e quase todos cobertos por testes).
- [Guia de desenvolvimento](docs/DESENVOLVIMENTO.md) (padrões de código,
  testes, depuração) e [próximos passos](docs/ROADMAP.md).

## Qualidade

- Compila com `-Wall -Wextra -Werror` (e mais) em `-O2`, sem nenhum aviso.
- **2280 verificações unitárias**: o código do kernel, da libpeach e da
  libpkg roda no Linux em 32 bits sob AddressSanitizer e UBSan (heap,
  `malloc`, strings, `printf`, caminhos, ELF, terminal ANSI, FAT16, a camada
  de disco sobre discos ATA de mentira, a pilha de rede e os sockets sobre
  uma placa de mentira, `inet_pton`, versões, SHA-256, manifesto, tar, banco
  de pacotes, instalação,
  atualização e remoção, repositórios e resolução de dependências). O
  driver FAT16 é testado contra imagens do `mkfs.fat` e conferido por
  `fsck.fat` e `mtools`; a instalação e a atualização são derrubadas por uma
  queda de energia simulada em **cada** passo, e os testes são validados por
  mutação (estragar o código de propósito precisa fazer algum teste falhar).
- **34 testes de integração**: o sistema boota no QEMU e é operado pela
  serial, cobrindo arquivos, nomes longos, `mv`/`cp`, edição de linha,
  discos em todas as posições IDE (inclusive sem volume ou com volume
  cortado), processos, falhas, `Ctrl+C`, vazamento de memória, testes
  internos (`selftest`), FPU/SSE com dois processos disputando os
  registradores (e numa CPU sem FXSAVE), a rede (DHCP e ARP conferidos no
  tráfego gravado, e também sem servidor ou sem placa), sockets (dentro do
  sistema pelo loopback, e UDP com um programa no host nos dois sentidos),
  o `pkg` instalando
  do repositório com dependências, atualizando (até a si mesmo), removendo
  e se recuperando de queda de energia, e a consistência dos discos depois
  de desligar.
- CI no GitHub Actions com a mesma imagem Docker.

## Licença

GPL v2 — veja [LICENSE](LICENSE).

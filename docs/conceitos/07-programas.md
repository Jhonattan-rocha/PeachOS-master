# 7. Programas de usuário: ELF, crt0 e libpeach

## 7.1 Escrevendo um programa novo

1. Crie uma pasta em `programs/`, por exemplo `programs/contar/contar.c`:

   ```c
   #include "peachos.h"
   #include "stdio/stdio.h"
   #include "stdlib/stdlib.h"

   int main(int argc, char** argv)
   {
       int n = argc > 1 ? atoi(argv[1]) : 5;
       for (int i = 1; i <= n; i++)
       {
           printf("%d\n", i);
           msleep(200);
       }
       return 0;
   }
   ```

2. Escreva a receita do pacote, `programs/contar/package.info`:

   ```
   name = contar
   version = 1.0.0-1
   description = Conta ate N, devagar
   license = GPL-2.0
   ```

3. `./peach build`. O Makefile trata toda pasta de `programs/` (menos
   `stdlib`) como um programa: compila, liga com a libpeach, empacota em
   `build/pkgs/contar.pkg` e põe no repositório (`1:/REPO`). Veja
   [pacotes](08-pacotes.md#88-como-o-disco-é-montado).
4. `./peach run` e, no shell, `pkg update` e `pkg install contar`. Para o
   programa já vir instalado no disco, acrescente `contar` ao `IMAGE_SET` do
   Makefile. `pkg remove contar` tira o programa do sistema.

## 7.2 O formato ELF

Um executável ELF32 tem um cabeçalho e uma tabela de **program headers**.
Cada `PT_LOAD` diz "copie `p_filesz` bytes a partir de `p_offset` no arquivo
para o endereço virtual `p_vaddr`, ocupando `p_memsz` bytes". A diferença
`p_memsz − p_filesz` é o `.bss`, que deve começar **zerado**.

```sh
./peach shell
i686-elf-readelf -lW build/programs/hello.elf
```

O linker script `programs/user.ld` coloca cada seção numa página nova a
partir de `0x00400000`. Assim o código fica somente leitura e os dados ficam
graváveis: o `crash write` comprova, porque escrever no próprio código dá
*page fault*.

`src/loader/formats/elfloader.c`:

1. lê o arquivo inteiro;
2. **valida** tudo antes de usar (`elf_validate`): assinatura, 32 bits,
   little-endian, executável i386, program headers e segmentos **dentro do
   arquivo** (com contas que não estouram 32 bits), endereços entre
   `0x00400000` e o heap do kernel, segmentos sem páginas em comum e o ponto
   de entrada dentro de um deles;
3. para cada `PT_LOAD`, aloca memória **própria**, copia os bytes do arquivo
   e deixa o resto zerado;
4. libera o arquivo. Só os segmentos ficam.

> **Bug P06 (original):** os segmentos eram mapeados direto sobre o arquivo
> carregado, e o `.bss` "via" o que vinha depois no arquivo (tabela de
> símbolos, strings de debug). No boot da versão de transição, isso fez o
> primeiro comando do shell falhar: a global `sp` do `strtok` começou com
> lixo em vez de NULL.

## 7.3 Do `_start` ao `main`

```
kernel: task_return → EIP = e_entry
  ↓
_start  (programs/stdlib/src/start.asm)
  call c_start ─────────────► c_start (start.c)
                                SYS_GET_ARGS → argc, argv
                                return main(argc, argv)
  push eax        ◄────────── (retorno de main)
  call exit       → SYS_EXIT: o kernel nunca volta
```

Por isso **retornar de `main`** encerra o processo com aquele código de
saída, que o shell mostra quando é diferente de zero:

```
0:/> hello a b
...
[hello terminou com codigo 2]
```

## 7.4 A libpeach

Biblioteca estática (`build/programs/libpeach.a`) ligada em todo programa.

| Header | Conteúdo |
|---|---|
| `peachos.h` | todas as syscalls, com nomes POSIX (`open`, `read`, `write`, `close`, `lseek`, `stat`, `fstat`, `readdir`, `mkdir`, `unlink`, `chdir`, `getcwd`, `getpid`, `kill`, `exit`, `msleep`...) e as do curso (`print`, `peachos_getkey`, `peachos_malloc`, `peachos_system`...) |
| `stdio/stdio.h` | `printf`, `dprintf(fd, ...)`, `puts`, `putchar`, `getchar` e arquivos com buffer: `FILE*`, `fopen`, `fgets`, `fgetc`, `fread`, `fwrite`, `fputs`, `fprintf`, `fseek`, `ftell`, `feof`, `fclose`, `stdin`/`stdout`/`stderr` |
| `stdlib/stdlib.h` | `malloc`, `free`, `realloc`, `calloc` (heap via `sbrk`, veja [memória](02-memoria.md#o-malloc-dos-programas)), `malloc_check`, `atoi`, `itoa`, `abs`, `exit`, `abort` |
| `string/string.h` | tudo de `lib/string.h` (inclui `strstr`, `strspn`, `strcspn`, `memchr`...) + `strtok`, `strdup`, `strndup` |
| `errno.h` | `errno`: o motivo da última falha de `fopen` e companhia |
| `ctype.h` | `isdigit`, `isspace`, `toupper`... (nomes padrão) |
| `lib/ctype.h` | `pl_isdigit`, `pl_toupper`... |
| `peachos/types.h` | structs da ABI (`peachos_stat`, `peachos_dirent`...) |
| `sys/socket.h`, `netinet/in.h`, `arpa/inet.h`, `sys/time.h` | sockets com os nomes do POSIX: `socket`, `bind`, `connect`, `sendto`, `recvfrom`, `send`, `recv`, `setsockopt`, `getsockname`, `sockaddr_in`, `htons`/`htonl`, `inet_pton`/`inet_ntop`, `timeval` (veja [sockets](10-sockets.md)) |

O `printf` dos programas e o `kprintf` do kernel usam **o mesmo código**
(`lib/printf.c`), coberto pelos testes unitários.

Os stubs de syscall são gerados pela macro `SYSCALL nome, número, nº_args`
em `peachos.asm`. Os detalhes estão em [syscalls](05-syscalls.md).

## 7.5 Lendo um arquivo linha a linha

```c
#include "stdio/stdio.h"
#include "errno.h"

FILE* f = fopen("0:/DOCS/hello.txt", "r");
if (!f)
{
    printf("erro: %s\n", peachos_strerror(errno));
    return 1;
}
char line[128];
while (fgets(line, sizeof(line), f))
{
    printf("> %s", line);
}
fclose(f);
```

`fgets` não faz uma syscall por caractere: o `FILE` lê 512 bytes de uma vez
(`BUFSIZ`) e entrega daí. Na escrita é o mesmo, e os dados vão para o disco
quando o buffer enche, no `fflush` ou no `fclose`. **Esquecer o `fclose`
perde o que estava no buffer.**

Quando `stdin` é o console, `fgets(buf, n, stdin)` lê uma linha inteira com
eco e Backspace, como um terminal Unix.

## 7.6 Terminal: cores, cursor e edição de linha

O terminal entende as sequências **ANSI** mais comuns, as mesmas de um
terminal Linux. O kernel as interpreta na tela VGA
(`src/video/terminal.c`) e a serial as repassa ao terminal do host, então os
dois lados mostram a mesma coisa:

```c
printf("\x1b[1;32mok\x1b[0m\n");    /* "ok" em verde claro */
printf("\x1b[31merro\x1b[0m\n");     /* vermelho */
printf("\x1b[2J\x1b[H");              /* limpa a tela e volta ao topo */
```

| Sequência | Efeito |
|---|---|
| `ESC[nA` `ESC[nB` `ESC[nC` `ESC[nD` | move o cursor n posições ↑ ↓ → ← |
| `ESC[l;cH` | cursor na linha l, coluna c (a partir de 1) |
| `ESC[K` / `ESC[2K` | apaga até o fim da linha / a linha inteira |
| `ESC[J` / `ESC[2J` | apaga até o fim da tela / a tela inteira |
| `ESC[0m` | cores normais |
| `ESC[1m` | cor clara |
| `ESC[30–37m` / `ESC[40–47m` / `ESC[90–97m` | frente / fundo / frente clara |

Para ler uma linha com edição, use `peachos_readline`:

```c
static struct peachos_history history;   /* opcional: NULL desliga */
char line[PEACHOS_LINE_MAX];
printf("nome> ");
peachos_readline(line, sizeof(line), &history);
```

O usuário edita com ← →, Home, End, Backspace, Delete, `Ctrl+A`/`E` (início e
fim), `Ctrl+U`/`K` (apagar até o início e até o fim) e navega no histórico
com ↑ ↓. Para redesenhar a linha, a função não precisa saber qual é o prompt:
ela volta o cursor até o começo do texto com `ESC[nD`, reescreve e apaga o
resto com `ESC[K`. Linhas maiores que 80 colunas ainda não são redesenhadas
corretamente.

As teclas especiais chegam como códigos de `peachos/keys.h` (`KEY_UP`...) para
quem lê o teclado diretamente com `peachos_getkeyblock()`.

## 7.7 Listando um diretório

```c
int fd = open("0:/BIN", "r");
struct peachos_dirent e;
while (readdir(fd, &e) > 0)
{
    printf("%s %s %u\n", e.name,
           (e.flags & PEACHOS_STAT_DIRECTORY) ? "<DIR>" : "",
           (unsigned)e.size);
}
close(fd);
```

## 7.8 Depurando um programa

```sh
./peach debug
(gdb) add-symbol-file build/programs/hello.elf
(gdb) break main
(gdb) continue
```

Durante o `debug` a tela do sistema fica num VNC: conecte um cliente VNC
(Remmina, TigerVNC, `vncviewer`...) em `localhost:5900` e digite `hello` no
shell. O GDB para no `main` do programa, mostrando o código-fonte.

## 7.9 Os programas que vêm com o sistema

| Programa | Para quê |
|---|---|
| `shell` | o interpretador de comandos (o processo inicial) |
| `hello` | mostra os argumentos recebidos |
| `blank` | demonstração de multitarefa (do curso): `blank A &`, `blank B &`, `ps`, `kill` |
| `crash` | provoca falhas de propósito para ver o isolamento: `null`, `kernel`, `write`, `div`, `priv`, `int`, `fpu`, `sse` |
| `selftest` | testes que rodam dentro do PeachOS (`selftest malloc`, `files`, `fpu`); usado pelos testes de integração |
| `pkg` | gerenciador de pacotes: `update`, `install`, `remove`, `list`, `search`, `info`...; veja [pacotes](08-pacotes.md) |
| `frase` | um provérbio ao acaso. **Não vem instalado**: `pkg install frase` (traz o `frase-dados`) |

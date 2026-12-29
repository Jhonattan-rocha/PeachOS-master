# A saga do `mkdir`

> Por que `mkdir 0:/TESTE` **criava a pasta no disco** e, logo depois,
> **o sistema inteiro começava a se comportar de forma bizarra**?

Este documento reconstrói, passo a passo, o que acontecia no código original
(commit `ae9b0da`). O `mkdir` não tinha *um* bug, e sim **sete**, que se
sobrepunham. Alguns ficavam escondidos atrás de outros, e por isso corrigir
um deles às vezes parecia "não mudar nada" ou até piorar.

Para ver o código original de qualquer arquivo citado:

```sh
git show ae9b0da:src/fs/fat/fat16.c | less -N
```

---

## Sumário

1. [O caminho completo de um `mkdir`](#1-o-caminho-completo-de-um-mkdir)
2. [Bug 1: o nó raiz que mora no endereço 0](#2-bug-1-o-nó-raiz-que-mora-no-endereço-0)
3. [Bug 2: liberar a raiz do sistema de arquivos (o principal)](#3-bug-2-liberar-a-raiz-do-sistema-de-arquivos)
4. [O efeito dominó: por que o `ls` seguinte quebra](#4-o-efeito-dominó-por-que-o-ls-seguinte-quebra)
5. [Bug 3: `disk_write_sector` e o DRQ que nunca vem](#5-bug-3-disk_write_sector-e-o-drq-que-nunca-vem)
6. [Bugs 4–7: a entrada de diretório gravada errada](#6-bugs-47-a-entrada-de-diretório-gravada-errada)
7. [Bônus: `copy_to_task` e o `ls` intermitente](#7-bônus-copy_to_task-e-o-ls-intermitente)
8. [Lições](#8-lições)
9. [Como ficou a correção](#9-como-ficou-a-correção)

---

## 1. O caminho completo de um `mkdir`

```mermaid
sequenceDiagram
    autonumber
    participant SH as shell (ring 3)
    participant LIB as stdlib (peachos.asm)
    participant CPU
    participant ISR as isr80h_wrapper (asm)
    participant K as isr80h_handler (C)
    participant FAT as fat16_mkdir
    participant D as disco (ATA)

    SH->>SH: readline → "mkdir 0:/TESTE"
    SH->>LIB: mkdir("0:/TESTE")
    LIB->>LIB: push ponteiro da string<br/>eax = 12
    LIB->>CPU: int 0x80
    CPU->>ISR: troca para ring 0, pilha esp0 (TSS)<br/>empilha SS, ESP, EFLAGS, CS, EIP
    ISR->>ISR: pushad; push esp; push eax
    ISR->>K: isr80h_handler(12, frame)
    K->>K: kernel_page() + salva registradores
    K->>K: task_get_stack_item(0) → ponteiro da string
    K->>K: copy_string_from_task → buf[1024]
    K->>FAT: fat16_mkdir(buf)
    FAT->>FAT: pathparser_parse  ⚠️ bug 1
    FAT->>FAT: fat16_get_directory_entry ⚠️ devolve a raiz "emprestada"
    FAT->>D: aloca cluster na FAT ⚠️ bug 3 (lento) / só FAT #1
    FAT->>D: grava entrada na raiz ⚠️ bugs 4–7
    FAT->>D: grava "." e ".."
    FAT->>FAT: fat16_fat_item_free(parent) 💥 bug 2
    K-->>ISR: return 0 (EAX)
    ISR-->>SH: popad; iretd
```

O diretório **é** criado no disco (passos 15–17). Os problemas aparecem
**depois**, por isso pareciam aleatórios.

---

## 2. Bug 1: o nó raiz que mora no endereço 0

`src/fs/pparser.c:37` (original):

```c
static struct path_root* pathparser_create_root(int drive_number)
{
    struct path_root* path_r = kzalloc(sizeof(struct path_root));
    ...
    struct path_part* root = NULL;   // ← ponteiro nulo
    root->part = "/";                // ← escreve no endereço 0x00000000
    root->next = NULL;               // ← escreve no endereço 0x00000004
    path_r->first = root;            // ← first = NULL
    return path_r;
}
```

Em um programa normal no Linux isso daria *segmentation fault* na hora.
No PeachOS **não dá erro**, porque:

- o kernel mapeia os 4 GiB inteiros em identidade (endereço virtual = físico),
  **inclusive a página 0**, marcada como presente;
- o endereço físico 0 guarda a IVT do modo real, que ninguém usa mais em
  modo protegido.

Ou seja, a escrita "funciona". Mas as consequências são:

| Consequência | Onde aparece |
|---|---|
| **Todo** caminho já analisado compartilha o mesmo "nó raiz" no endereço 0. Analisar um segundo caminho sobrescreve o `next` do primeiro. | qualquer função que guarde dois `path_root` ao mesmo tempo |
| `pathparser_free` começa por `root->first` (= `NULL`), então **nunca libera nenhuma parte**: vazam 2 blocos (8 KiB) por componente do caminho, a cada `ls`, `cat`, `mkdir` e `fopen`. | `pparser.c:101` |
| `fat16_get_directory_entry(disk, parsed->first)` recebe `path == NULL`. | ver bug 2 |
| Com otimização (`-O2`), o GCC enxerga a escrita em `NULL` como *comportamento indefinido* e pode trocar o código por uma instrução `ud2` (trava). Por isso o projeto "só funcionava" em `-O0`. | todo o kernel |

---

## 3. Bug 2: liberar a raiz do sistema de arquivos

Este é **o** bug. Ele está espalhado em dois lugares.

### 3.1 A raiz é devolvida "emprestada"

`src/fs/fat/fat16.c:749` (original):

```c
struct fat_item *fat16_get_directory_entry(struct disk *disk, struct path_part *path)
{
    struct fat_private *fat_private = disk->fs_private;
    struct fat_item *current_item = 0;
    struct fat_item *root_item = fat16_find_item_in_directory(
        disk, &fat_private->root_directory, path->part);   // linha 753: usa path...

    if (!path || !path->part) {                             // linha 756: ...e só depois testa se é NULL
        current_item = kzalloc(sizeof(struct fat_item));
        current_item->type = FAT_ITEM_TYPE_DIRECTORY;
        current_item->directory = &fat_private->root_directory;  // linha 761 ⚠️
        return current_item;
    }
    ...
```

Na linha 761, o `fat_item` devolvido aponta para **dentro** da estrutura
`fat_private`, que é o estado global do sistema de arquivos e foi alocado no boot.
Quem recebe esse item não tem como saber que não é dono daquela memória.

### 3.2 E quem recebe libera

`src/fs/fat/fat16.c:1132` (fim do `fat16_mkdir`):

```c
cleanup:
    if (parent_item) fat16_fat_item_free(parent_item);
```

que chama:

```c
void fat16_free_directory(struct fat_directory *directory)
{
    ...
    if (directory->item)
        kfree(directory->item);   // ① libera o cache de entradas da raiz
    kfree(directory);             // ② "libera" &fat_private->root_directory
}
```

### 3.3 O que `kfree(&fat_private->root_directory)` faz de verdade

O heap do kernel trabalha em **blocos de 4096 bytes** e não confere se o ponteiro
recebido é mesmo o início de uma alocação. Ele só divide:

```c
int heap_address_to_block(struct heap* heap, void* address)
{
    return ((int)(address - heap->saddr)) / PEACHOS_HEAP_BLOCK_SIZE;
}
```

Fazendo as contas com o layout real do boot:

| Alocação no boot (`fat16_resolve`) | Bloco | Endereço |
|---|---|---|
| `fat_private` (`kzalloc`) | 0 | `0x01000000` |
| `cluster_read_stream` | 1 | `0x01001000` |
| `fat_read_stream` | 2 | `0x01002000` |
| `directory_stream` | 3 | `0x01003000` |
| *(stream temporário, liberado em seguida)* | 4 | `0x01004000` |
| `root_directory.item` (64 entradas × 32 B) | 5 | `0x01005000` |

`struct fat_h` ocupa 62 bytes; com o alinhamento de 4 da `struct fat_directory`
que vem depois, `root_directory` começa no deslocamento `0x40`:

```
&fat_private->root_directory = 0x01000040
(0x01000040 - 0x01000000) / 4096 = 0      → bloco 0 = o próprio fat_private!
```

Então o `mkdir`:

- ① libera o **bloco 5**: o cache das entradas da raiz, que continua sendo
  referenciado por `fat_private->root_directory.item`;
- ② libera o **bloco 0**: o `fat_private` **inteiro**, ou seja, cabeçalho FAT,
  geometria do disco e ponteiros dos streams.

Nada quebra **na hora**. O ponteiro `disk->fs_private` continua apontando para
`0x01000000`, e os dados ainda estão lá. Ficou só uma **bomba-relógio**.

```
Heap depois do mkdir:
┌──────────┬──────────┬──────────┬──────────┬──────────┬──────────┬───
│ bloco 0  │ bloco 1  │ bloco 2  │ bloco 3  │ bloco 4  │ bloco 5  │
│ LIVRE ✗  │ stream   │ stream   │ stream   │ (paging) │ LIVRE ✗  │
│fat_private│         │          │          │          │ itens raiz│
└──────────┴──────────┴──────────┴──────────┴──────────┴──────────┴───
     ▲                                                     ▲
     └── disk->fs_private ainda aponta aqui    root_directory.item aponta aqui
```

---

## 4. O efeito dominó: por que o `ls` seguinte quebra

O alocador (`heap_get_start_block`) sempre procura **o primeiro bloco livre a
partir do início**. Depois do `mkdir`, o primeiro bloco livre é o **bloco 0**.

E o próximo `kzalloc` vem muito rápido:

1. Assim que a syscall retorna, o shell faz `print("\n")` (syscall 1).
2. A syscall chama `copy_string_from_task`, que faz `kzalloc(1024)` para o buffer
   temporário e **recebe o bloco 0**.
3. O `kzalloc` **zera** o bloco: o cabeçalho FAT, a geometria e os ponteiros dos
   streams viram zeros. Em seguida `"\n"` é copiado para lá, e o bloco é liberado
   de novo.
4. Isso se repete a cada `print` do prompt (`"0:/"`, `"> "`).
5. No comando seguinte, o shell chama `peachos_parse_command`, que pede memória
   com `peachos_malloc` (syscall 4). O kernel faz `process_malloc` →
   `kzalloc(516)` → bloco 0 de novo, agora **mapeado como memória do usuário**,
   e o shell escreve `"ls"` nele.
6. Agora `disk->fs_private` aponta para uma `struct command_argument` do shell.

Quando o `ls` chega ao FAT16:

```c
struct fat_private *fat_private = disk->fs_private;   // = string "ls\0\0\0..."
primary_header->sectors_per_cluster                   // = 0
fat_private->directory_stream                         // = NULL
```

A partir daí, dependendo do comando, você via:

- **nomes sem sentido no `ls`**: com `reserved_sectors = 0` e `fat_copies = 0`,
  a "raiz" passa a ser lida do **setor 0**, o boot sector, e os bytes do
  bootloader são interpretados como entradas de diretório;
- **travamento**: `diskstreamer_seek(NULL, …)` escreve no endereço 0 (de novo!)
  ou ocorre uma divisão por `sectors_per_cluster * 512 = 0` → exceção #0;
- **divisão por zero que congela tudo**: a exceção #0 apontava para `idt_zero`,
  uma função C que termina com `ret` em vez de `iret`
  (veja [ANALISE.md#I01](ANALISE.md#interrupções)). A CPU "retorna" para um
  endereço lido da pilha errada;
- **o shell corrompendo o kernel e vice-versa**: o mesmo bloco físico é memória
  do usuário *e* estrutura do kernel.

Por isso **mexer no próprio `mkdir` não resolvia**: o defeito explodia em
outro comando, às vezes vários comandos depois.

### 4.1 Reproduzindo no binário original

O binário original foi bootado no QEMU e os comandos foram digitados pelo
monitor (`sendkey`). O texto de cada tela foi lido direto da memória de vídeo
(`xp /8000xh 0xb8000`), inclusive as linhas que o terminal sem rolagem
escreveu **abaixo** da linha 25 e que não apareciam na tela (bug B05).

**Antes do `mkdir`**, tudo certo:

```
0:/> ls 0:/
FILES
EXE
FS
TESTE          ← criado por um mkdir anterior
TESTE          ← duplicado: o mkdir não verifica se o nome já existe (bug F08)

0:/> ls 0:/FILES
.
..
Ah             ← entrada de nome longo (LFN) do hello.txt exibida como arquivo (bug F09)
HELLO.TXT
```

**Depois de `mkdir 0:/TESTE`** (o `mkdir` em si informa sucesso):

```
Alucou um cluster
Alocou o diretorio

0:/> ls 0:/
                         ← nada: o fat_private foi zerado e a raiz "tem 0 entradas"
0:/> ls 0:/
                         ← continua vazio
0:/> ls 0:/FILES
Erro ao ler diretório    ← a busca em subpastas também morreu
```

O diretório **foi gravado** no disco, mas o kernel perdeu o próprio estado
do sistema de arquivos e só voltava a funcionar depois de reiniciar.

---

## 5. Bug 3: `disk_write_sector` e o DRQ que nunca vem

O histórico do git conta essa parte:

| Commit | O que mudou | Sintoma |
|---|---|---|
| `99b318d` | primeira versão: `FLUSH CACHE (0xE7)` enviado **dentro** do loop, após cada setor | o comando de escrita é interrompido no meio |
| `61c9043` | espera `BSY=0, DRDY=1` antes do comando; flush movido para o fim; *timeout* após cada setor | **toda** escrita retornava `-EIO` com "Timeout esperando o disco" |
| `ae9b0da` | `if (retry <= 0 && c & 0x01)` | o erro sumiu, mas a causa não |

O protocolo ATA PIO de escrita funciona assim:

```
para cada setor:
    espere BSY = 0 e DRQ = 1   ← o disco pede dados
    envie 256 words
espere BSY = 0                 ← o disco terminou o comando
```

Depois do **último** setor o disco **não pede mais dados**, então DRQ nunca volta
a 1. O loop original esperava exatamente por DRQ:

```c
while (!(c & 0x08) && !(c & 0x01) && retry--)   // disk.c:98 — espera DRQ ou ERR
```

Por isso esgotava as 100.000 iterações (cada `inb` é uma saída da VM no QEMU,
o que dá dezenas de milissegundos) e caía no *timeout*. A escrita em si **tinha
dado certo**; o erro era do código de espera. Na versão final o `if` foi mudado
para ignorar o *timeout*, e o sintoma sumiu, mas cada setor escrito continuou
pagando essa espera inteira.

A correção é esperar a condição certa em cada fase: **DRQ antes de enviar dados**
e **BSY=0 depois do último setor**, sempre verificando `ERR`/`DF`.

---

## 6. Bugs 4–7: a entrada de diretório gravada errada

Mesmo sem o bug 2, o diretório criado ficava **inválido** para outros sistemas
(Linux, `fsck.fat`, Windows):

| # | Problema | Linha (original) | Consequência |
|---|---|---|---|
| 4 | `fat16_format_filename` preenche só os 8 bytes do nome com espaços; a extensão fica com bytes `0x00` | `fat16.c:1048` | nome curto inválido; `fsck.fat` reclama |
| 5 | `..` recebe `fat16_get_first_cluster(parent_dir->item)`, o cluster da **primeira entrada da raiz** (ex.: a pasta `EXE`) | `fat16.c:1126` | `cd ..` levaria para a pasta errada; pela especificação, `..` de um filho da raiz aponta para o cluster **0** |
| 6 | o cluster é alocado só na **FAT #1**; a FAT #2 (cópia) fica desatualizada | `fat16.c:458` | `fsck.fat` acusa diferença entre as FATs |
| 7 | só 64 bytes do cluster novo são gravados; o resto (64 KiB com 128 setores/cluster) mantém o conteúdo antigo | `fat16.c:1128` | se o cluster já tinha sido usado, aparecem entradas-fantasma dentro da pasta nova |

E mais duas limitações de projeto:

- **subpastas não funcionavam**: `fat16_add_directory_item` usa `sector_pos`
  e `ending_sector_pos`, que só são preenchidos para a raiz. Para qualquer
  outro diretório o total calculado é 0 e a função devolve `-ENOSPC`
  (`fat16.c:505`);
- `mkdir` não verificava se o nome **já existia**.

---

## 7. Bônus: `copy_to_task` e o `ls` intermitente

O último commit tentava resolver "como devolver dados do kernel para a
userland". A syscall 15 (`lss`) copia os nomes para o buffer do shell com:

```c
// src/task/task.c:260 (original)
void* tmp = kzalloc(size);                        // buffer novo do kernel
memcpy(tmp, src, size);
paging_map(task->page_directory, dest_virtual, tmp, ...);  // ⚠️ remapeia a página do USUÁRIO
paging_switch(task->page_directory);
for (...) p[i] = ((char*)tmp)[i];                 // copia tmp para... tmp
kernel_page();
kfree(tmp);                                       // ⚠️ libera a página que o usuário agora enxerga
```

`paging_map` só aceita endereços alinhados em 4096:

- **`dest_virtual` não alinhado** (quase sempre): `paging_map` falha em
  silêncio e a cópia é feita direto pelo mapeamento existente. Funciona,
  por sorte;
- **`dest_virtual` alinhado** (quando `items[i]` cai exatamente no início de uma
  página, cerca de 6% das vezes, dependendo da profundidade da pilha): a
  página do shell passa a apontar para `tmp`, que é **liberado** em seguida.
  Daí em diante, a pilha do shell e o próximo `kmalloc` do kernel dividem a
  mesma memória física.

É o tipo mais cruel de bug: **intermitente**, e muda conforme o tamanho das
variáveis locais.

A forma certa de copiar entre kernel e usuário está em
[`docs/conceitos/05-syscalls.md`](../conceitos/05-syscalls.md#8-copiando-dados-com-segurança):
**traduzir** o endereço virtual do usuário para físico, página por página,
validando as permissões, sem nunca alterar o mapeamento do processo.

---

## 8. Lições

1. **Quem aloca, libera.** Uma função que às vezes devolve memória própria e
   às vezes memória "emprestada" é armadilha garantida. Ou sempre devolva uma
   cópia, ou marque no tipo quem é o dono.
2. **`free` precisa validar o ponteiro.** Um heap que aceita qualquer endereço
   transforma um erro de ponteiro em corrupção silenciosa. O heap corrigido
   recusa ponteiros que não sejam o *início* de uma alocação (e entra em
   `panic` em modo de depuração).
3. **Escrever em `NULL` não é "funcionar".** Em kernel não existe
   *segfault* para avisar. Comportamento indefinido parece funcionar até o
   compilador mudar de ideia.
4. **O sintoma aparece longe da causa.** Use-after-free explode no *próximo*
   usuário da memória. A ferramenta certa é testar a lógica fora do kernel
   com AddressSanitizer, e é isso que `tests/unit/` faz agora.
5. **Leia o protocolo do hardware.** O *timeout* do disco não era "o QEMU
   sendo lento", era uma espera pela condição errada.

---

## 9. Como ficou a correção

Cada bug da saga e o que o substituiu (commit `fa92a02`):

| Bug | Correção | Onde | Teste que pegaria a volta |
|---|---|---|---|
| 1 — nó raiz no endereço 0 | parser reescrito; a raiz é `first == NULL`; tudo numa alocação só | `src/fs/pparser.c` | `pparser/parse_parts`, `parse_uses_one_allocation` |
| 2 — raiz "emprestada" e liberada | driver FAT16 reescrito: cada `open` cria uma `struct fat_file` própria, nada aponta para dentro do `fat_private`; e `kfree` recusa ponteiro do meio de uma alocação com `panic` | `src/fs/fat/fat16.c`, `src/memory/heap/heap.c` | `heap/free_validates_pointer`, `fat16/mkdir_everywhere`, `mkdir_nao_quebra_o_sistema` |
| 3 — espera pelo DRQ que não vem | DRQ antes de cada setor, BSY=0 depois do último, checagem de ERR/DF | `src/disk/disk.c` | toda escrita dos testes é conferida por `fsck.fat` |
| 4 — extensão com `NUL` | `fat_name_from_string` completa com espaços e valida os caracteres | `fat16.c` | `fsck.fat` nos testes |
| 5 — `..` errado | `..` recebe o cluster do pai, ou 0 se for a raiz | `fat16_mkdir` | `fsck.fat` nos testes |
| 6 — só a FAT #1 | `fat_set_entry` grava em todas as cópias | `fat16.c` | teste de mutação: gravar só a FAT #1 reprova 6 testes |
| 7 — cluster com lixo | `fat_alloc_cluster` zera o cluster novo | `fat16.c` | `fat16/directory_grows` |
| subpastas e duplicados | diretórios identificados pelo primeiro cluster; busca antes de criar | `fat16.c` | `fat16/mkdir_everywhere` |
| bônus — `copy_to_task` | `copy_to_user`, que traduz e valida sem alterar mapeamentos | `src/task/uaccess.c` | `arquivos`, `sem_vazamento_de_memoria` |

Os mesmos comandos da seção 4.1, no sistema revitalizado:

```
0:/> mkdir TESTE
0:/> ls
  <DIR>     DOCS
  <DIR>     BIN
  <DIR>     TESTE
0:/> ls
  <DIR>     DOCS
  <DIR>     BIN
  <DIR>     TESTE
0:/> mkdir TESTE
mkdir: TESTE: ja existe
0:/> mkdir TESTE/SUB
0:/> cat DOCS/hello.txt
Ola do PeachOS! Este arquivo veio de rootfs/DOCS/hello.txt
```

E depois de desligar, o Linux concorda com o que foi gravado:

```sh
$ fsck.fat -n build/os.img
fsck.fat 4.2 (2021-01-31)
build/os.img: 10 files, 40/16088 clusters
```

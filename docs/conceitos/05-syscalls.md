# 5. Chamadas de sistema: como o C conversa com o kernel

> Pré-requisitos: [interrupções](03-interrupcoes.md) e [processos](04-processos.md).

Um programa em ring 3 **não pode** chamar uma função do kernel. O código do
kernel está em páginas de supervisor (o programa nem consegue ler) e a CPU
não deixa o ring 3 saltar para o ring 0. A única porta de entrada é uma
**interrupção de software**: `int 0x80`. Este documento segue uma chamada real
do começo ao fim, mostrando cada byte que muda de lugar.

## Sumário

1. [A viagem completa de um `open`](#1-a-viagem-completa-de-um-open)
2. [Passo 1 — o C chama o stub](#2-passo-1--o-c-chama-o-stub)
3. [Passo 2 — o stub prepara a pilha e executa `int 0x80`](#3-passo-2--o-stub-prepara-a-pilha-e-executa-int-0x80)
4. [Passo 3 — a CPU troca de pilha e de privilégio](#4-passo-3--a-cpu-troca-de-pilha-e-de-privilégio)
5. [Passo 4 — o stub do kernel monta o frame](#5-passo-4--o-stub-do-kernel-monta-o-frame)
6. [Passo 5 — o C do kernel lê os argumentos](#6-passo-5--o-c-do-kernel-lê-os-argumentos)
7. [Passo 6 — o resultado volta em EAX](#7-passo-6--o-resultado-volta-em-eax)
8. [Copiando dados com segurança](#8-copiando-dados-com-segurança)
9. [Syscalls que esperam: bloqueio e reinício](#9-syscalls-que-esperam-bloqueio-e-reinício)
10. [Como era no código original](#10-como-era-no-código-original)
11. [Receita: criando uma syscall nova](#11-receita-criando-uma-syscall-nova)
12. [Tabela de syscalls](#12-tabela-de-syscalls)

---

## 1. A viagem completa de um `open`

```mermaid
sequenceDiagram
    autonumber
    participant C as programa (C, ring 3)
    participant S as stub open (peachos.asm)
    participant CPU
    participant A as isr_common (idt.asm)
    participant H as interrupt_handler (idt.c)
    participant O as isr80h_command_open (fs.c)
    participant V as VFS / FAT16

    C->>S: open("0:/DOCS/hello.txt", "r")
    S->>S: reempilha mode e path · EAX = 10
    S->>CPU: int 0x80
    CPU->>CPU: lê SS0:ESP0 da TSS → pilha do kernel<br/>empilha SS, ESP, EFLAGS, CS, EIP do usuário
    CPU->>A: salta para isr128 (ring 0, IF = 0)
    A->>A: push 0 (erro) · push 0x80 · pushad
    A->>H: interrupt_handler(frame)
    H->>H: kernel_page() · salva registradores na task
    H->>O: isr80h_handle_command(10)
    O->>O: copy_from_user: lê path e mode<br/>da PILHA do usuário
    O->>O: strncpy_from_user: copia a STRING
    O->>V: vfs_open("0:/DOCS/hello.txt", "r")
    V-->>O: descritor 1 (da VFS)
    O-->>H: fd do processo = 3
    H->>H: frame->eax = 3 · task_page()
    H-->>A: retorna
    A->>A: popad (EAX ← 3) · iretd
    A-->>S: volta ao ring 3, depois do int 0x80
    S-->>C: return 3
```

---

## 2. Passo 1 — o C chama o stub

```c
int fd = open("0:/DOCS/hello.txt", "r");
```

Para o compilador, `open` é uma função C comum, declarada em
`programs/stdlib/src/peachos.h`. Pela convenção **cdecl** do i386, os
argumentos vão para a pilha **da direita para a esquerda** e o `call` empilha
o endereço de retorno:

```
pilha do USUÁRIO ao entrar no stub (cresce para baixo ↓)

  endereço        conteúdo
  0x003FFF68      0x00402010  ← mode  (ponteiro para "r" no .rodata)
  0x003FFF64      0x00402000  ← path  (ponteiro para "0:/DOCS/hello.txt")
  0x003FFF60      0x0040015A  ← endereço de retorno   ← ESP
```

Os endereços são ilustrativos, mas as regiões são as reais: a pilha do
programa fica logo abaixo de `0x00400000` e as strings literais ficam no
`.rodata` do ELF, a partir de `0x00400000`.

Repare: o kernel só recebe **ponteiros**, que são **endereços virtuais do
processo**. O texto `"0:/DOCS/hello.txt"` continua na memória do programa.

---

## 3. Passo 2 — o stub prepara a pilha e executa `int 0x80`

Todos os stubs são gerados por uma macro em
`programs/stdlib/src/peachos.asm`. A linha `SYSCALL open, 10, 2` vira:

```nasm
open:
    push ebp
    mov ebp, esp              ; [ebp+4] = retorno, [ebp+8] = path, [ebp+12] = mode
    push dword [ebp+12]       ; mode  ┐ reempilhados do ÚLTIMO para o primeiro,
    push dword [ebp+8]        ; path  ┘ então o 1º argumento fica no topo
    mov eax, 10               ; SYS_OPEN (include/peachos/syscall.h)
    int 0x80
    add esp, 8                ; desfaz os dois push
    pop ebp
    ret                       ; EAX já contém o resultado
```

No instante do `int 0x80`:

```
pilha do USUÁRIO

  0x003FFF5C      (EBP antigo)
  0x003FFF58      0x00402010  ← mode   = [ESP + 4]  → argumento 1
  0x003FFF54      0x00402000  ← path   = [ESP + 0]  → argumento 0   ← ESP
```

**Por que reempilhar?** Para o kernel encontrar o argumento *i* sempre em
`ESP + 4·i`, independentemente de quantas coisas o compilador empilhou antes.
É a convenção do curso, e foi mantida.

---

## 4. Passo 3 — a CPU troca de pilha e de privilégio

A entrada 0x80 da IDT é um *interrupt gate* com **DPL 3** (`0xEE`): é a
única que o ring 3 pode chamar com `int`. As outras têm DPL 0. No código
original todas tinham DPL 3, e um programa podia "forjar" exceções com
`int 13`. O programa `crash int` testa exatamente isso.

Como a interrupção muda o nível de privilégio (3 → 0), a CPU, **em hardware**:

1. lê `SS0:ESP0` da **TSS**, que aponta para `kernel_interrupt_stack` em
   `src/gdt/gdt.c`;
2. troca para essa pilha;
3. empilha nela o estado do usuário: `SS`, `ESP`, `EFLAGS`, `CS`, `EIP`;
4. zera `IF` (interrupções desligadas, porque é um *interrupt gate*);
5. salta para o endereço do tratador registrado na IDT: `isr128`.

```
pilha do KERNEL (kernel_interrupt_stack)

  topo (ESP0) →
                  0x00000023   SS do usuário     ┐
                  0x003FFF54   ESP do usuário    │ empilhados
                  0x00000202   EFLAGS            │ pela CPU
                  0x0000001B   CS do usuário     │
                  0x00400172   EIP (após int)    ┘   ← ESP
```

Por que uma pilha separada? Se o kernel usasse a pilha do programa, um
programa com ESP inválido derrubaria o kernel, ou poderia ler o que o kernel
deixou lá. Com a pilha própria, o ring 0 só confia na memória dele.

---

## 5. Passo 4 — o stub do kernel monta o frame

`src/idt/idt.asm` tem um stub por vetor. O de 0x80 é:

```nasm
isr128:
    push dword 0          ; código de erro "falso" (a CPU só empilha em algumas exceções)
    push dword 128        ; número do vetor
    jmp isr_common

isr_common:
    pushad                ; EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI
    cld
    push esp              ; argumento: ponteiro para o frame
    call interrupt_handler
    add esp, 4
    popad
    add esp, 8            ; descarta int_no e error_code
    iretd
```

Agora a pilha do kernel tem exatamente o formato de
`struct interrupt_frame` (`src/idt/idt.h`):

```
pilha do KERNEL                              struct interrupt_frame
                  0x00000023   SS            ← frame->ss
                  0x003FFF54   ESP usuário   ← frame->esp
                  0x00000202   EFLAGS        ← frame->flags
                  0x0000001B   CS            ← frame->cs
                  0x00400172   EIP           ← frame->ip
                  0x00000000   error_code    ← frame->error_code
                  0x00000080   int_no        ← frame->int_no
                  0x0000000A   EAX (= 10!)   ← frame->eax    ┐
                  ...          ECX           ← frame->ecx    │
                  ...          EDX           ← frame->edx    │ pushad
                  ...          EBX           ← frame->ebx    │
                  ...          ESP (kernel)  ← frame->reserved
                  ...          EBP           ← frame->ebp    │
                  ...          ESI           ← frame->esi    │
  frame ──────►   ...          EDI           ← frame->edi    ┘
                  frame        (argumento de interrupt_handler)
```

A struct é só uma "lente" sobre essa região da pilha: `frame->eax` **é** o
EAX salvo pelo `pushad`.

---

## 6. Passo 5 — o C do kernel lê os argumentos

`interrupt_handler` (`src/idt/idt.c`):

```c
kernel_page();                      /* CR3 = diretório do kernel, DS = 0x10 */
task_current_save_state(frame);     /* copia o frame para task->registers   */
...
frame->eax = isr80h_handle_command(frame->eax, frame);   /* 10 → open */
```

O tratador de `SYS_OPEN` (`src/isr80h/fs.c`):

```c
int isr80h_command_open(struct task* task)
{
    uint32_t path_ptr, mode_ptr;
    SYSCALL_ARG(task, 0, path_ptr);     /* lê [ESP do usuário + 0] */
    SYSCALL_ARG(task, 1, mode_ptr);     /* lê [ESP do usuário + 4] */

    char path[PEACHOS_MAX_PATH];
    isr80h_user_path(task, path_ptr, path);   /* copia a string + resolve o cwd */
    ...
    int vfs_fd = vfs_open(path, mode);
    return process_fd_install(task->process, vfs_fd);
}
```

São **duas leituras diferentes** da memória do usuário:

| O quê | Onde mora | Como o kernel lê |
|---|---|---|
| os ponteiros `path` e `mode` | na **pilha** do usuário, em `ESP + 4·i` | `task_get_syscall_arg` → `copy_from_user` (4 bytes) |
| o texto `"0:/DOCS/hello.txt"` | no **.rodata** do programa | `strncpy_from_user` até achar o `'\0'` |

O kernel **nunca** faz `*(char*)path_ptr`. Na próxima seção você vê por quê.

---

## 7. Passo 6 — o resultado volta em EAX

O tratador devolve `3` (o primeiro fd livre: 0, 1 e 2 são teclado e tela).
`interrupt_handler` grava `frame->eax = 3`, ou seja, **sobrescreve o EAX salvo
na pilha**. Na volta:

```nasm
popad     ; ... e o EAX volta da pilha valendo 3, não mais 10
add esp, 8
iretd     ; desempilha EIP, CS, EFLAGS, ESP, SS: volta ao ring 3
```

O `iretd` restaura o ESP do usuário e continua no `add esp, 8` do stub, que
faz `ret` com EAX = 3. Para o C, `open` simplesmente "retornou 3".

**Convenção de retorno** (vale para todas as syscalls): `>= 0` é sucesso, e
`< 0` é o código de erro negado (`-ENOENT` = -16). O texto vem de
`peachos_strerror()` (`lib/strerror.c`), compartilhado entre kernel e
programas.

---

## 8. Copiando dados com segurança

Esta é a pergunta do último commit antes da revitalização: *"como retornar
dados do kernel para a userland de maneira segura"*. São três problemas
diferentes.

### 8.1 O endereço é virtual, e de outro espaço

`0x003FFF54` no processo é a pilha dele. No diretório de páginas do kernel,
`0x003FFF54` é só um endereço físico qualquer. O kernel precisa **traduzir**
o endereço usando as tabelas de páginas **do processo**.

### 8.2 O ponteiro pode ser lixo ou malicioso

`NULL`, um endereço do kernel (`0x00100000`), uma página não mapeada, ou um
buffer que começa numa página válida e **termina** numa inválida.
Desreferenciar qualquer um deles dentro do kernel ou trava o sistema ou vaza
dados do kernel para o programa.

### 8.3 A solução: `copy_from_user` / `copy_to_user`

`src/task/uaccess.c` percorre o buffer **página por página**:

```
copy_to_user(task, udst = 0x003FFE00, ksrc, n = 300)

  udst ────────────────┬────────── 300 bytes ──────────┐
                       ▼                               ▼
  páginas virtuais:  [ 0x003FF000 – 0x003FFFFF ]   (1 página: 1 tradução)

  para cada pedaço dentro de uma página:
    1. PDE e PTE do processo para o endereço
    2. exige PRESENTE + USUÁRIO (+ ESCRITA, se for copy_to_user)
       └─ falhou?  →  -EFAULT  (o programa recebe um erro; o kernel segue vivo)
    3. físico = (PTE & ~0xFFF) | (endereço & 0xFFF)
    4. memcpy(físico, ksrc, pedaço)   ← o kernel enxerga toda a RAM em identidade
```

Pontos importantes:

- **Nenhum mapeamento é alterado.** A cópia lê as tabelas, não escreve nelas.
- **A permissão é a do usuário.** Mesmo que a página exista, se ela é só de
  supervisor (memória do kernel) ou só de leitura (código do programa), a
  cópia falha. O kernel não vira "procurador" do programa para acessar o
  que ele não poderia.
- **Strings**: `strncpy_from_user` faz o mesmo, byte a byte, até o `'\0'` ou o
  limite (`-ENAMETOOLONG`).

### 8.4 Os três jeitos de devolver dados

| Tamanho do dado | Mecanismo | Exemplo |
|---|---|---|
| um número | **EAX** | `getpid()`, `open()` devolvendo o fd |
| uma struct | o programa passa um ponteiro; o kernel faz `copy_to_user` | `stat(path, &st)`, `readdir(fd, &ent)` |
| um buffer variável | ponteiro + tamanho; `copy_to_user` em pedaços de 512 B | `read(fd, buf, n)` |

---

## 9. Syscalls que esperam: bloqueio e reinício

Algumas syscalls não têm resposta imediata: `getkey` sem tecla no buffer,
`sleep`, ou `system` enquanto o filho roda. O código original resolvia com
*busy-wait*: o shell chamava `getkey` em laço, milhares de vezes por segundo,
gastando CPU.

Agora o kernel **tira a tarefa da fila** e roda outra (ou fica em `hlt`).

### 9.1 Reinício (teclado)

```c
/* src/isr80h/io.c */
char c = keyboard_pop(task->process);
if (c || !wait)
    return c;
isr80h_block_and_restart(task, WAIT_KEYBOARD);   /* não retorna */
```

```c
/* src/isr80h/isr80h.c */
task->registers.ip -= 2;    /* `int 0x80` tem 2 bytes (CD 80): volta para ele */
task_block(task, reason, task->registers.eax);   /* EAX continua = nº da syscall */
task_run_next();            /* roda outra tarefa; esta pilha do kernel é abandonada */
```

Quando chega uma tecla, `keyboard_push` só marca a tarefa como pronta. Ao
voltar a rodar, ela **executa o `int 0x80` de novo**, com o mesmo EAX e os
mesmos argumentos ainda na pilha, e desta vez encontra a tecla. Para o
programa, a chamada só demorou.

### 9.2 Resultado entregue (processo filho)

`SYS_SYSTEM` em primeiro plano bloqueia o pai **sem** recuar o EIP. Quando o
filho termina, `process_exit` faz:

```c
task_wake(parent->task, exit_code);   /* registers.eax = código de saída */
```

O pai continua **depois** do `int 0x80`, com o código de saída do filho em
EAX, que é o retorno de `peachos_system()`.

### 9.3 Por que abandonar a pilha do kernel é seguro

Toda entrada vinda do ring 3 começa no **topo** de `ESP0`. O kernel não guarda
nada importante na pilha entre uma syscall e outra: o estado do programa fica
em `task->registers`. Quando a tarefa volta, `task_return`
(`src/task/task.asm`) monta um frame novo de `iretd` a partir desses
registradores.

### 9.4 Reinício com prazo (`recvfrom`)

O `recvfrom` espera um datagrama, mas com `SO_RCVTIMEO` só até um prazo.
São duas coisas que podem acordar a tarefa: o datagrama chegar (a placa
interrompe, a pilha entrega ao socket, `socket_wakeup` desbloqueia) ou o
timer ver o prazo vencido. Nos dois casos a syscall **roda de novo** desde o
começo, como no teclado.

O cuidado é o prazo não recomeçar a cada volta. Se a syscall calculasse
"agora + 200 ms" toda vez que roda, nunca venceria. Por isso o socket guarda
quem está esperando e até quando:

```c
/* src/isr80h/net.c */
if (s->waiter != task) {               /* primeira vez: marca o prazo */
    s->waiter = task;
    s->deadline = now + ms_to_ticks(s->recv_timeout_ms);
} else if (prazo vencido) {            /* uma volta, e o prazo passou */
    s->waiter = NULL;
    return -EAGAIN;
}
isr80h_block_and_restart_until(task, WAIT_SOCKET, s->deadline);
```

Qualquer saída da syscall (dado, erro ou prazo) limpa o `waiter`, e a
próxima chamada começa um prazo novo. Um mutante que tira o `if (s->waiter
!= task)` faz o `selftest sockets` travar: é assim que se sabe que o teste
cobre isso.

---

## 10. Como era no código original

| Aspecto | Original (`ae9b0da`) | Agora |
|---|---|---|
| retorno | stub guardava o resultado numa **variável global** `tmp_res` e o recolocava em EAX depois do `popad` | o C escreve `frame->eax`; o `popad` já entrega o valor |
| leitura de argumento | `task_get_stack_item`: trocava o CR3 para o do processo e lia `((uint32_t*)esp)[i]` **sem validar** | `copy_from_user` com validação de página e permissão |
| leitura de string | `copy_string_from_task`: alocava 4 KiB, **mapeava** no processo, copiava, desfazia o mapeamento; ignorava erros | `strncpy_from_user`, sem tocar nos mapeamentos |
| devolver dados | `copy_to_task` **remapeava a página do usuário** para um buffer temporário e o **liberava** ([bug P01](../bugs/saga-do-mkdir.md#7-bônus-copy_to_task-e-o-ls-intermitente)) | `copy_to_user` |
| argumentos de `system` | `task_virtual_address_to_physical` seguido de uso direto dos ponteiros `next` da lista do usuário | cada nó copiado com `copy_from_user` |
| espera | *busy-wait* no shell; o retorno de `system` era **7** (o EAX salvo) | bloqueio + reinício / `task_wake` com o código de saída |

Um detalhe sobre a `tmp_res` global. Ela "funcionava" porque as syscalls
rodam com interrupções desligadas e nunca há duas ao mesmo tempo. Mas uma
syscall que **troca de tarefa** (6 e 7) nunca chegava ao `mov [tmp_res], eax`:
ela saltava direto para outro processo com `task_return`. O processo que
chamou voltava mais tarde com o EAX salvo na entrada, que era o **número da
syscall**. Por isso `peachos_system` "retornava 7" (bug P04).

---

## 11. Receita: criando uma syscall nova

O exemplo real é a `SYS_UNAME`, que devolve o nome do sistema e a versão da
ABI. Ela foi acrescentada seguindo estes passos.

1. **Número** — em `include/peachos/syscall.h`, acrescente **antes** de
   `SYS_COUNT`. Nunca reaproveite nem reordene números: a ABI v1 está
   congelada e só cresce no fim.
   ```c
   SYS_UNAME,           /**< (struct peachos_uname* out) — sistema, versão, ABI */
   ```
   Se a syscall troca uma struct, ela vai em `include/peachos/types.h`, com
   tipos de tamanho fixo (`uint32_t`, `char[16]`), porque kernel e programas
   são compilados separadamente.
2. **Tratador** — num arquivo de `src/isr80h/` (aqui, `misc.c`):
   ```c
   int isr80h_command_uname(struct task* task)
   {
       uint32_t out_ptr;
       SYSCALL_ARG(task, 0, out_ptr);

       struct peachos_uname info;
       memset(&info, 0, sizeof(info));          /* nada de lixo da pilha do kernel */
       strlcpy(info.sysname, "PeachOS", sizeof(info.sysname));
       ...
       info.abi_version = PEACHOS_ABI_VERSION;
       return copy_to_user(task, (void*)out_ptr, &info, sizeof(info));
   }
   ```
   Regras: argumentos **só** via `SYSCALL_ARG`; memória do usuário **só** via
   `copy_from_user`/`copy_to_user`/`strncpy_from_user`; erro =
   `return -ECODIGO`. O `memset` não é enfeite: sem ele, os bytes de
   preenchimento da struct levariam para o programa o que estava antes na
   pilha do kernel.
3. **Registro** — declare em `src/isr80h/isr80h.h` e registre em
   `isr80h_register_commands()`. Se esquecer, o kernel entra em `panic` no
   boot com "syscall N sem tratador".
4. **Stub** — em `programs/stdlib/src/peachos.asm`, e o protótipo em
   `peachos.h`:
   ```nasm
   SYSCALL uname, 33, 1
   ```
5. **Teste** — o comando `uname` do shell usa a syscall, e o teste de
   integração `comandos_internos` confere a saída.

---

## 12. Tabela de syscalls

Fonte da verdade: `include/peachos/syscall.h`.

| Nº | Nome | Argumentos | Retorno |
|---:|---|---|---|
| 0 | `SYS_SUM` | `a, b` | `a + b` (teste do curso) |
| 1 | `SYS_PRINT` | `str` | 0 |
| 2 | `SYS_GETKEY` | `wait` | tecla ou 0; com `wait`, bloqueia |
| 3 | `SYS_PUTCHAR` | `c` | 0 |
| 4 | `SYS_MALLOC` | `size` | ponteiro ou 0 |
| 5 | `SYS_FREE` | `ptr` | 0 |
| 6 | `SYS_EXEC` | `path` | pid (segundo plano) |
| 7 | `SYS_SYSTEM` | `args, flags` | código de saída, ou pid com `PEACHOS_SYSTEM_BACKGROUND` |
| 8 | `SYS_GET_ARGS` | `struct process_arguments*` | 0 |
| 9 | `SYS_EXIT` | `code` | não retorna |
| 10 | `SYS_OPEN` | `path, mode` | fd |
| 11 | `SYS_READ` | `fd, buf, n` | bytes lidos (0 = fim) |
| 12 | `SYS_WRITE` | `fd, buf, n` | bytes escritos |
| 13 | `SYS_CLOSE` | `fd` | 0 |
| 14 | `SYS_SEEK` | `fd, offset, whence` | nova posição |
| 15 | `SYS_FSTAT` | `fd, struct peachos_stat*` | 0 |
| 16 | `SYS_STAT` | `path, struct peachos_stat*` | 0 |
| 17 | `SYS_READDIR` | `fd, struct peachos_dirent*` | 1, ou 0 no fim |
| 18 | `SYS_MKDIR` | `path` | 0 |
| 19 | `SYS_UNLINK` | `path` | 0 |
| 20 | `SYS_CHDIR` | `path` | 0 |
| 21 | `SYS_GETCWD` | `buf, size` | 0 |
| 22 | `SYS_CLEAR` | — | 0 |
| 23 | `SYS_SLEEP` | `ms` | 0 |
| 24 | `SYS_UPTIME` | — | milissegundos |
| 25 | `SYS_MEMINFO` | `struct peachos_meminfo*` | 0 |
| 26 | `SYS_PROCINFO` | `slot, struct peachos_procinfo*` | 1 = existe, 0 = vazio, erro no fim |
| 27 | `SYS_KILL` | `pid` | 0 |
| 28 | `SYS_GETPID` | — | pid |
| 29 | `SYS_POWEROFF` | — | não retorna |
| 30 | `SYS_REBOOT` | — | não retorna |
| 31 | `SYS_SBRK` | `increment` | fim anterior do heap do usuário (o `malloc` usa) |
| 32 | `SYS_RENAME` | `from, to` | 0 (renomeia ou move no mesmo disco) |
| 33 | `SYS_UNAME` | `struct peachos_uname*` | 0 (sistema, versão, arquitetura, ABI, nº de syscalls) |
| 34 | `SYS_DISKINFO` | `index, struct peachos_diskinfo*` | 0, ou `-ENODEV` se o disco `index:/` não existe |
| 35 | `SYS_SOCKET` | `family, type, protocol` | fd ([sockets](10-sockets.md)) |
| 36 | `SYS_BIND` | `fd, struct peachos_sockaddr_in*, len` | 0 |
| 37 | `SYS_CONNECT` | `fd, struct peachos_sockaddr_in*, len` | 0 (`AF_UNSPEC` desfaz) |
| 38 | `SYS_SENDTO` | `fd, buf, n, flags, to, to_len` | bytes enviados |
| 39 | `SYS_RECVFROM` | `fd, buf, n, flags, from, from_len*` | bytes recebidos; `-EAGAIN` se nada chegou a tempo |
| 40 | `SYS_SETSOCKOPT` | `fd, level, option, value, len` | 0 (`SO_BROADCAST`, `SO_RCVTIMEO`) |
| 41 | `SYS_GETSOCKNAME` | `fd, struct peachos_sockaddr_in*, len*` | 0 |
| 42 | `SYS_NETINFO` | `index, struct peachos_netinfo*` | 0, ou `-ENODEV` se não há a placa `index` |

**ABI v1 congelada.** Esta tabela só cresce para baixo. Números, argumentos e
structs existentes não mudam (`PEACHOS_ABI_VERSION` em `syscall.h`). Um
programa pode consultar `syscall_count` no `uname` para saber se o kernel
conhece uma syscall mais nova que ele quer usar.

A `SYS_DISKINFO` foi a primeira acrescentada depois do congelamento, e
mostra a regra funcionando: número novo no fim, struct nova
(`peachos_diskinfo`), nenhuma mudança no que já existia. Um programa antigo
continua rodando; um programa novo num kernel antigo vê `syscall_count = 34`
e sabe que ela não existe. As de socket (35–42) vieram do mesmo jeito, com
as structs num cabeçalho próprio (`include/peachos/socket.h`) e códigos de
erro novos no fim de `errno.h` (28–38).

Os fds 0, 1 e 2 de todo processo são o console: ler do 0 lê o teclado
(bloqueando), escrever no 1 ou no 2 escreve na tela e na serial.

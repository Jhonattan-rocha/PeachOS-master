# 4. Processos, tarefas e o escalonador

## 4.1 Processo × tarefa

| | `struct process` (`src/task/process.h`) | `struct task` (`src/task/task.h`) |
|---|---|---|
| representa | um programa carregado e **seus recursos** | uma **linha de execução** |
| guarda | segmentos, pilha, `malloc`s, arquivos abertos, `cwd`, buffer de teclado, argumentos, pai | registradores salvos, diretório de páginas, estado |
| quantidade | até 16 | uma por processo (threads seriam várias) |

## 4.2 Carregando um programa

`process_load("0:/BIN/hello.elf", pai, &p)`:

```mermaid
flowchart TD
    A[slot livre na tabela<br/>de processos] --> B[elf_load: lê o arquivo,<br/>valida e copia cada<br/>segmento PT_LOAD]
    B --> C[pilha de 64 KiB]
    C --> D[task_new: diretório<br/>compartilhado com o kernel,<br/>registradores iniciais]
    D --> E[mapeia segmentos em 0x400000+<br/>e a pilha em 0x3F0000]
    E --> F[stdin/stdout/stderr = console<br/>cwd herdado do pai]
    F --> G[tarefa entra na fila: READY]
```

Registradores iniciais:

| Registrador | Valor | Por quê |
|---|---|---|
| `EIP` | `e_entry` do ELF (`_start`) | onde o programa começa |
| `ESP` | `0x00400000` | topo da pilha (cresce para baixo) |
| `CS` / `SS` | `0x1B` / `0x23` | seletores de ring 3 |
| `EFLAGS` | `0x202` | `IF = 1`: o programa pode ser interrompido |

Os argumentos (`argv`) são montados numa única alocação do processo:
`[ptr0][ptr1]…[NULL]["texto0\0"]["texto1\0"]…`. O `crt0` busca esses
argumentos com `SYS_GET_ARGS` antes de chamar `main`.

## 4.3 Indo para o ring 3: o truque do `iretd`

Não existe instrução "salte para o ring 3". `task_return`
(`src/task/task.asm`) monta na pilha um frame **igual** ao que a CPU montaria
se tivesse sido interrompida no ring 3, e executa `iretd`:

```nasm
push dword [ebx+44]   ; SS  = 0x23
push dword [ebx+40]   ; ESP = pilha do usuário
push eax              ; EFLAGS com IF = 1
push dword [ebx+32]   ; CS  = 0x1B   ← RPL 3: o iretd troca o privilégio
push dword [ebx+28]   ; EIP
; ... restaura os registradores gerais ...
iretd
```

É a mesma instrução que encerra uma syscall. Para a CPU, "entrar num programa
pela primeira vez" e "voltar de uma interrupção" são a mesma coisa.

## 4.4 O escalonador (`src/task/task.c`)

Rodízio (*round-robin*) entre as tarefas **prontas**:

```
estados:   READY ──(syscall que espera)──► BLOCKED
             ▲                                │
             └──(tecla / filho saiu / tempo)──┘

motivos de espera (task->wait):
  WAIT_KEYBOARD   getkey/read sem tecla no buffer
  WAIT_CHILD      system() esperando o filho terminar
  WAIT_SLEEP      sleep(ms) até o tick marcado
```

`task_run_next()` nunca retorna:

```c
for (;;) {
    process_ensure_init();                 /* sem shell? cria um */
    struct task* next = task_pick_next();  /* próxima READY depois da última */
    if (next) {
        task_switch(next);                 /* CR3 = diretório dela */
        task_return(&next->registers);     /* iretd para o programa */
    }
    current_task = NULL;
    __asm__("sti; hlt; cli");              /* ninguém pronto: dorme até uma IRQ */
}
```

Ele é chamado quando:

- o **timer** interrompe um programa (preempção);
- uma syscall **bloqueia** (`getkey` sem tecla, `sleep`, `system`);
- um processo **termina** (`exit`, exceção, `Ctrl+C`, `kill`).

O `hlt` faz a CPU (e o QEMU) ficar parada de verdade quando não há o que
fazer. No original, o shell girava em *busy-wait* chamando `getkey`, e a CPU
ficava em 100% o tempo todo.

## 4.5 Primeiro plano, `system` e `Ctrl+C`

O **processo em primeiro plano** recebe o teclado. Quando o shell executa
`hello` sem `&`:

1. `SYS_SYSTEM` carrega o filho, que passa a ser o primeiro plano;
2. o shell é **bloqueado** (`WAIT_CHILD`, `wait_pid` = pid do filho);
3. o filho roda; quando termina, `process_exit`:
   - acorda o pai com `task_wake(pai, código_de_saída)`;
   - devolve o primeiro plano ao pai;
   - libera tudo do filho;
4. o shell volta e recebe o código de saída como retorno de `peachos_system`.

Com `&` (`PEACHOS_SYSTEM_BACKGROUND`), o shell recebe o **pid** na hora e os
dois rodam juntos.

`Ctrl+C` chama `process_interrupt_foreground()`, que encerra o processo em
primeiro plano com código **130**, exceto o shell inicial.

> **Bug P04 (original):** o shell e o filho rodavam ao mesmo tempo, e o shell
> girava esperando teclas que iam para o filho. O retorno de `peachos_system`
> era **7**, o número da syscall que tinha ficado em EAX.

## 4.6 Códigos de saída

| Código | Significado |
|---|---|
| 0–255 | o retorno de `main` ou o argumento de `exit` (só os 8 bits baixos) |
| 128 + N | morto pela exceção N (*page fault* = 142) |
| 130 | `Ctrl+C` ou `kill` |
| negativo (no shell) | o programa **nem começou**: `-ENOENT`, `-EINFORMAT`... |

## 4.7 O processo inicial (init)

O primeiro programa é o shell (`PEACHOS_INIT_PROGRAM` em `src/config.h`),
marcado com `is_init`. Ele não pode ser morto com `kill`. Se terminar (comando
`exit` ou exceção), `process_ensure_init` carrega um novo na próxima passada
do escalonador.

> **Bug P05 (original):** quando o último processo terminava, o kernel entrava
> em `panic("No processes to switch too")`.

## 4.8 Arquivos de um processo

Cada processo tem 16 descritores. Os três primeiros são o console:

| fd | Destino |
|---|---|
| 0 | teclado (`read` bloqueia até ter tecla; `Ctrl+D` = fim) |
| 1, 2 | tela + serial |
| 3–15 | arquivos abertos com `open`, que apontam para descritores da VFS |

Ao terminar, todos os arquivos abertos são fechados automaticamente.

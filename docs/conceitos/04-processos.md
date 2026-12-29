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
             └─(tecla / filho saiu / datagrama / prazo)─┘

motivos de espera (task->wait):
  WAIT_KEYBOARD   getkey/read sem tecla no buffer
  WAIT_CHILD      system() esperando o filho terminar
  WAIT_SLEEP      sleep(ms) até o tick marcado
  WAIT_SOCKET     recvfrom sem datagrama na fila
```

Qualquer espera pode ter **prazo** (`task_block_until`): `task->timed` e
`task->wake_tick`. A cada tique, o timer acorda quem tem prazo vencido. O
`sleep` é só uma espera em que nada mais acorda a tarefa; o `recvfrom` com
`SO_RCVTIMEO` é acordado pelo que vier primeiro, o datagrama ou o prazo
([syscalls, 9.4](05-syscalls.md#94-reinício-com-prazo-recvfrom)).

`task_run_next()` nunca retorna:

```c
for (;;) {
    process_ensure_init();                 /* sem shell? cria um */
    struct task* next = task_pick_next();  /* próxima READY depois da última */
    if (next) {
        task_switch(next);                 /* CR3 e FPU dela (4.5) */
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

## 4.5 Ponto flutuante: os registradores que o `iretd` não troca

A `struct registers` guarda os registradores **gerais** (EAX...EDI, EIP,
ESP, EFLAGS). Mas um programa também usa outros:

| Registradores | Para quê | Tamanho |
|---|---|---|
| `st0`–`st7` + FCW, FSW... | x87: `float`/`double` no código i686 | 8 × 80 bits |
| `xmm0`–`xmm7` + MXCSR | SSE: ponto flutuante e vetores (Rust e compiladores modernos usam até para copiar structs) | 8 × 128 bits |

Até esta versão o kernel não trocava nenhum deles. Bastavam dois programas
com `double` rodando juntos para um corromper a conta do outro: o processo A
é interrompido no meio de uma soma, B roda e deixa o `st0` dele, A volta
somando no valor de B.

### Como o kernel troca (`src/cpu/fpu.c`)

A instrução `fxsave` grava tudo isso (512 bytes) na memória, e `fxrstor` lê
de volta. Cada `struct task` tem a sua área. A solução óbvia seria salvar e
restaurar a cada interrupção, mas dá para fazer melhor:

1. **O kernel nunca usa a FPU.** Ele é compilado com `-mgeneral-regs-only`:
   o compilador recusa (ou troca por rotina em software) qualquer conta de
   ponto flutuante. Então, enquanto o kernel atende uma interrupção, os
   registradores da FPU continuam **intactos**, com os valores do programa
   interrompido.
2. O kernel lembra de **quem é** o conteúdo atual da FPU (o "dono"). No
   `task_switch`, se a próxima tarefa já é a dona, não faz nada (o caso
   comum: uma syscall que volta para o mesmo programa). Se é outra, faz
   `fxsave` na dona e `fxrstor` na nova:

   ```c
   void fpu_switch(struct fpu_state* next) {
       if (next == owner) return;      /* os registradores já são dela */
       if (owner) fxsave(owner);
       fxrstor(next);
       owner = next;
   }
   ```
3. **Todo processo começa limpo**: zeros nos registradores e as palavras de
   controle padrão (FCW `0x037F`, MXCSR `0x1F80`, exceções mascaradas). Sem
   isso, um processo novo leria o que o anterior deixou, o que seria um
   vazamento de dados entre processos.
4. Quando uma tarefa morre, `fpu_release` esquece que ela era a dona. Uma
   tarefa nova alocada no mesmo endereço não pode ser confundida com a
   antiga.

### A alternativa "preguiçosa", e por que não

Os sistemas dos anos 90 trocavam a FPU sob demanda: a cada troca de tarefa,
ligavam o bit `CR0.TS`, e a primeira instrução de FPU da tarefa nova causava
a exceção 7 (#NM), cujo tratador fazia a troca. Economiza quando quase
ninguém usa ponto flutuante. Hoje quase todo programa usa SSE (o `memcpy` da
glibc, por exemplo), então a exceção acontece sempre e sai mais caro. Pior:
em 2018 descobriu-se que, nos processadores com execução especulativa, os
registradores do dono anterior podiam vazar para a tarefa nova antes da
exceção (*LazyFP*, CVE-2018-3665). O Linux passou a trocar sempre, como
fazemos aqui.

### Ligando a FPU na CPU

| Bit | Valor | Por quê |
|---|---|---|
| `CR0.EM` | 0 | 1 faria toda instrução de FPU virar #NM (sem FPU) |
| `CR0.MP` | 1 | `wait`/`fwait` respeitam o `TS` |
| `CR0.NE` | 1 | erro do x87 vira a **exceção 16** (#MF); com 0, viraria a IRQ 13 do PC antigo, que ninguém trata |
| `CR4.OSFXSR` | 1 | "o SO salva com `fxsave`": sem ele, o SSE nem funciona |
| `CR4.OSXMMEXCPT` | 1 | erro do SSE vira a **exceção 19** (#XM) |

O `cpuid` diz se a CPU tem `FXSR` e `SSE`. Sem `FXSR`, o kernel liga
`CR0.EM` e avisa no boot (`[aviso] CPU sem FXSAVE: ponto flutuante
desligado`): só o programa que tentar usar ponto flutuante é encerrado
("Coprocessador ausente"). O teste `cpu_sem_fxsave` boota o QEMU com
`-cpu qemu32,-fxsr,-sse,-sse2` para conferir isso.

### Os testes

- `selftest fpu` confere o estado inicial limpo, cria um processo que suja a
  FPU sem parar e, 20 vezes, enche `xmm0–7`, `st0–st7`, FCW e MXCSR, dorme e
  confere que nada mudou. Depois faz uma conta comum em C (soma de 1/i² até
  10⁶, em `double`) enquanto o outro processo atrapalha. O teste de
  integração roda duas vezes seguidas: a segunda veria os restos da
  primeira.
- `crash fpu` desmascara a divisão por zero do x87: exceção 16, código 144.
  `crash sse` faz o mesmo no SSE. Numa CPU real dá a exceção 19, mas o QEMU
  sem KVM não implementa a #XM: só marca a flag no MXCSR, e o `crash` avisa.
- Mutação: com a troca desligada (o kernel antigo), ou sem o `fxsave` da
  dona, o `selftest fpu` falha nas duas partes; com o estado inicial zerado,
  falha a conferência das palavras de controle.

## 4.6 Primeiro plano, `system` e `Ctrl+C`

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

## 4.7 Códigos de saída

| Código | Significado |
|---|---|
| 0–255 | o retorno de `main` ou o argumento de `exit` (só os 8 bits baixos) |
| 128 + N | morto pela exceção N (*page fault* = 142) |
| 130 | `Ctrl+C` ou `kill` |
| negativo (no shell) | o programa **nem começou**: `-ENOENT`, `-EINFORMAT`... |

## 4.8 O processo inicial (init)

O primeiro programa é o shell (`PEACHOS_INIT_PROGRAM` em `src/config.h`),
marcado com `is_init`. Ele não pode ser morto com `kill`. Se terminar (comando
`exit` ou exceção), `process_ensure_init` carrega um novo na próxima passada
do escalonador.

> **Bug P05 (original):** quando o último processo terminava, o kernel entrava
> em `panic("No processes to switch too")`.

## 4.9 Arquivos de um processo

Cada processo tem 16 descritores. Os três primeiros são o console:

| fd | Destino |
|---|---|
| 0 | teclado (`read` bloqueia até ter tecla; `Ctrl+D` = fim) |
| 1, 2 | tela + serial |
| 3–15 | arquivos abertos com `open`, que apontam para descritores da VFS |

Ao terminar, todos os arquivos abertos são fechados automaticamente.

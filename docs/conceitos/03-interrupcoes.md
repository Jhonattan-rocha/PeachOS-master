# 3. Interrupções, exceções e IRQs

Uma **interrupção** faz a CPU parar o que está executando, salvar o mínimo
necessário na pilha e saltar para um tratador. Ela tem três origens:

| Origem | Vetores no PeachOS | Exemplos |
|---|---|---|
| **exceções** (a própria CPU) | 0–31 | divisão por zero (0), proteção geral (13), *page fault* (14) |
| **IRQs** (hardware, via PIC) | 32–47 (`0x20–0x2F`) | timer (32), teclado (33), serial COM1 (36) |
| **software** (`int N`) | 128 (`0x80`) | chamadas de sistema |

## 3.1 A IDT

A **Interrupt Descriptor Table** (`src/idt/idt.c`) tem 256 entradas, uma por
vetor. Cada uma diz qual código executar e quem pode disparar com `int`:

```c
struct idt_desc {
    uint16_t offset_1;    /* bits 0–15 do tratador  */
    uint16_t selector;    /* 0x08: código do kernel */
    uint8_t  zero;
    uint8_t  type_attr;   /* 0x8E ou 0xEE           */
    uint16_t offset_2;    /* bits 16–31             */
};
```

- `0x8E`: presente, **DPL 0**, *interrupt gate* de 32 bits. Usado em tudo,
  menos na syscall.
- `0xEE`: o mesmo com **DPL 3**. Só o vetor `0x80`, para o ring 3 poder
  executar `int 0x80`.

Um *interrupt gate* zera `IF` ao entrar: enquanto o kernel trata uma
interrupção, nenhuma outra chega. O kernel do PeachOS nunca é interrompido no
meio do seu próprio código, e isso dispensa travas (*locks*).

## 3.2 Os stubs (`src/idt/idt.asm`)

Algumas exceções empilham um **código de erro** e outras não:

```
              com código de erro          sem código de erro
              ──────────────────          ──────────────────
              SS, ESP (se veio do ring 3)  SS, ESP (se veio do ring 3)
              EFLAGS                       EFLAGS
              CS                           CS
              EIP                          EIP
              error_code   ← CPU
```

Para o C sempre ver o mesmo formato, cada vetor tem um stub. Os vetores
8, 10–14, 17, 21, 29 e 30 (`ISR_ERR`) só empilham o número. Os demais
(`ISR_NOERR`) empilham `0` no lugar do código de erro e depois o número. Ambos
seguem para `isr_common`, que faz `pushad` e chama
`interrupt_handler(struct interrupt_frame*)`.

> **Bug I02 (original):** um único stub para todos os vetores. Nas exceções
> com código de erro, o `ip` do frame lia o código de erro, o `cs` lia o EIP e
> assim por diante.
>
> **Bug I01 (original):** `idt_set(0, idt_zero)` apontava a exceção 0
> **direto para uma função C**, que termina com `ret` e não `iret`. Uma divisão
> por zero desempilhava o EIP errado e travava a máquina.

## 3.3 `interrupt_handler`

```c
void interrupt_handler(struct interrupt_frame* frame)
{
    bool from_user = (frame->cs & 3) == 3;      /* RPL do CS interrompido */

    kernel_page();                              /* diretório + seletores do kernel */
    if (from_user)
        task_current_save_state(frame);         /* guarda os registradores do programa */

    if (vector == 0x80)        frame->eax = isr80h_handle_command(...);
    else if (vector < 32)      handle_exception(frame);
    else if (callback[vector]) callback[vector](frame);

    if (é IRQ)                 pic_send_eoi(irq);

    if (from_user) {
        if (!task_is_runnable(task_current()))  /* morreu (Ctrl+C) ou bloqueou */
            task_run_next();
        task_page();                            /* volta ao diretório do processo */
    }
}
```

**Por que distinguir `from_user`?** Quando não há tarefa pronta, o kernel
espera em `sti; hlt` (ver [processos](04-processos.md)). Uma IRQ que chega aí
interrompe **o próprio kernel**: não há registradores de programa para salvar,
e a CPU não troca de pilha. O tratador só acorda tarefas, e o laço do
escalonador decide o que rodar.

## 3.4 Exceções

`handle_exception` olha de onde a exceção veio:

- **De um programa** (ring 3): mostra o motivo e encerra **só ele**:
  ```
  [kernel] processo '0:/BIN/crash.elf' (pid 1) encerrado: Page fault em EIP=0040004b (endereco 00000000)
  ```
  Código de saída = 128 + número da exceção, como os sinais do Unix:
  *page fault* (14) = **142**, proteção geral (13) = **141**. Para *page
  faults*, o endereço que causou a falha vem do registrador `CR2`. As de
  ponto flutuante (7, 16 e 19) estão em
  [processos](04-processos.md#45-ponto-flutuante-os-registradores-que-o-iretd-não-troca).
- **Do kernel** (ring 0): é bug do kernel. `panic` com o dump dos
  registradores. Continuar seria trabalhar sobre um estado corrompido.

> **Bug I05 (original):** qualquer exceção matava o processo atual **em
> silêncio**, inclusive as causadas pelo kernel, o que escondia bugs.

## 3.5 O PIC 8259 (`src/drivers/pic.c`)

São dois chips em cascata: o escravo fica ligado na IRQ 2 do mestre. A BIOS
os deixa entregando as IRQs 0–7 nos vetores 8–15, que colidem com as
exceções da CPU (8 = *double fault*!). Por isso o kernel **remapeia**:

```
IRQ 0–7  (mestre)  → vetores 0x20–0x27
IRQ 8–15 (escravo) → vetores 0x28–0x2F
```

Todas começam **mascaradas**, menos a cascata (2), e cada driver libera a
sua: timer (0), teclado (1), COM1 (4) e a placa de rede (a 11, no escravo,
que a BIOS escolhe; veja [rede](09-rede.md)). Ao final do tratamento é preciso enviar
**EOI** (*end of interrupt*), senão o PIC não entrega mais IRQs. Para IRQs do
escravo, o EOI vai para os dois chips.

> **Bug I03 (original):** só o mestre era remapeado; o escravo continuava em
> `0x70–0x77` e nunca recebia EOI.

O disco ATA é usado com espera ativa (*polling*), e o kernel desliga a IRQ
dele (bit `nIEN` na porta `0x3F6`).

## 3.6 O timer e a preempção

O PIT (`src/drivers/pit.c`) dispara a IRQ 0 **100 vezes por segundo**. A cada
*tick*:

1. `pit_tick()` incrementa o contador (base de `uptime` e `sleep`);
2. `task_wake_sleepers()` acorda quem pediu `sleep` e já venceu;
3. se o tick interrompeu um programa, `task_run_next()` passa a vez para o
   próximo da fila. É isso que faz dois `blank &` se alternarem mesmo sem
   nenhum dos dois "ceder" a CPU (**multitarefa preemptiva**).

## 3.7 Teclado e serial

- **Teclado PS/2** (`src/keyboard/classic.c`): a IRQ 1 lê **um** scancode da
  porta `0x60`, rastreia Shift/Ctrl/Caps Lock e o prefixo `0xE0` das teclas
  estendidas, e traduz para um caractere.
- **Serial COM1** (`src/drivers/serial.c`): a IRQ 4 lê os bytes recebidos.
  `\r` e `\n` viram Enter, e `DEL` vira Backspace.

Os dois chamam `keyboard_push(c)` (`src/keyboard/keyboard.c`), que coloca o
caractere no buffer do **processo em primeiro plano** e o acorda se estava
esperando tecla. `Ctrl+C` (0x03) encerra o processo em primeiro plano.

**Teclas especiais.** Setas, Home, End, Delete, PgUp e PgDn não têm código
ASCII. Os dois drivers as traduzem para a mesma faixa `0x80–0x88`
(`include/peachos/keys.h`):

| Tecla | Teclado PS/2 (scancode) | Serial (sequência ANSI) | Código |
|---|---|---|---|
| ↑ ↓ → ← | `E0 48` `E0 50` `E0 4D` `E0 4B` | `ESC[A` `ESC[B` `ESC[C` `ESC[D` | `KEY_UP`... |
| Home / End | `E0 47` / `E0 4F` | `ESC[H` / `ESC[F` (ou `ESC[1~` / `ESC[4~`) | `KEY_HOME` / `KEY_END` |
| Delete | `E0 53` | `ESC[3~` | `KEY_DELETE` |

O driver serial guarda o estado da sequência entre um byte e outro (`ESC`,
depois `[`, depois número e letra), porque cada byte chega numa interrupção
separada.

> **Bug K01 (original):** a IRQ do teclado lia a porta `0x60` **duas** vezes
> "para limpar a fila", e o segundo scancode se perdia quando havia dois.

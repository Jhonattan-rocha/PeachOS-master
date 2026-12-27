#ifndef PEACHOS_TASK_H
#define PEACHOS_TASK_H

/**
 * @file task.h
 * @brief Tarefas (threads de execução) e o escalonador round-robin.
 *
 * Cada processo tem uma tarefa. A tarefa guarda os registradores do
 * programa enquanto ele não está rodando e o diretório de páginas dele.
 *
 * Estados:
 *   READY    pode rodar (o escalonador escolhe em rodízio)
 *   BLOCKED  esperando algo: tecla, filho terminar ou tempo passar
 *
 * Quando nenhuma tarefa está pronta, o kernel fica em `hlt` (CPU parada até
 * a próxima interrupção) em vez de girar em espera ativa como antes.
 */

#include <stdint.h>
#include <stdbool.h>
#include "config.h"
#include "cpu/fpu.h"
#include "memory/paging/paging.h"

struct interrupt_frame;
struct process;

/* A ordem dos campos é usada por task.asm (deslocamentos fixos). */
struct registers
{
    uint32_t edi;     /*  0 */
    uint32_t esi;     /*  4 */
    uint32_t ebp;     /*  8 */
    uint32_t ebx;     /* 12 */
    uint32_t edx;     /* 16 */
    uint32_t ecx;     /* 20 */
    uint32_t eax;     /* 24 */
    uint32_t ip;      /* 28 */
    uint32_t cs;      /* 32 */
    uint32_t flags;   /* 36 */
    uint32_t esp;     /* 40 */
    uint32_t ss;      /* 44 */
};

enum task_state
{
    TASK_READY,
    TASK_BLOCKED,
};

enum task_wait
{
    WAIT_NONE,
    WAIT_KEYBOARD,   /* SYS_GETKEY sem tecla no buffer      */
    WAIT_CHILD,      /* SYS_SYSTEM em primeiro plano        */
    WAIT_SLEEP,      /* SYS_SLEEP                           */
};

struct task
{
    struct paging_4gb_chunk* page_directory;
    struct registers registers;
    struct process* process;

    enum task_state state;
    enum task_wait wait;
    uint32_t wake_tick;   /* WAIT_SLEEP */
    int wait_pid;         /* WAIT_CHILD */

    struct task* next;
    struct task* prev;

    /* x87/SSE (cpu/fpu.h). Alinhado em 16: o kzalloc devolve blocos de
     * 4 KiB, então o alinhamento da struct é respeitado. */
    struct fpu_state fpu;
};

/** Cria a tarefa do processo (estado READY, no fim da fila). */
struct task* task_new(struct process* process);
void task_free(struct task* task);

/** Tarefa em execução, ou NULL se o kernel está ocioso. */
struct task* task_current(void);

/** Torna @p task a atual: diretório de páginas e registradores da FPU dela. */
int task_switch(struct task* task);

/** Volta para o diretório de páginas e seletores da tarefa atual. */
int task_page(void);
int task_page_task(struct task* task);

/** Copia os registradores do frame de interrupção para a tarefa atual. */
void task_current_save_state(struct interrupt_frame* frame);

bool task_is_runnable(struct task* task);

/** Bloqueia a tarefa; ao acordar ela verá @p resume_value em EAX. */
void task_block(struct task* task, enum task_wait reason, uint32_t resume_value);

/** Acorda a tarefa sem mexer nos registradores (syscall reiniciada). */
void task_unblock(struct task* task);

/** Acorda a tarefa; @p result vira o valor de retorno da syscall. */
void task_wake(struct task* task, uint32_t result);

/** Acorda as tarefas cujo sleep venceu (chamado pelo timer). */
void task_wake_sleepers(void);

/**
 * O escalonador: escolhe a próxima tarefa pronta (rodízio) e salta para
 * ela; se nenhuma estiver pronta, espera interrupções com `hlt`.
 * Nunca retorna.
 */
void task_run_next(void) __attribute__((noreturn));

/* task.asm */
void task_return(struct registers* regs) __attribute__((noreturn));
void restore_general_purpose_registers(struct registers* regs);
void user_registers(void);

#endif

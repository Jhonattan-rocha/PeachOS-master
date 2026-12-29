#include "task/task.h"
#include "task/process.h"
#include "idt/idt.h"
#include "drivers/pit.h"
#include "memory/heap/kheap.h"
#include "kernel.h"
#include "status.h"
#include "lib/string.h"

#define EFLAGS_INTERRUPTS 0x200
#define EFLAGS_RESERVED   0x002

static struct task* current_task = NULL;
static struct task* task_head = NULL;
static struct task* task_tail = NULL;

/* Última tarefa escolhida: o rodízio continua a partir dela. */
static struct task* rr_cursor = NULL;

struct task* task_current(void)
{
    return current_task;
}

static int task_init(struct task* task, struct process* process)
{
    memset(task, 0, sizeof(struct task));

    /* Compartilha as tabelas do kernel (somente supervisor); o processo
     * só ganha cópias das tabelas que alterar ao mapear o programa. */
    task->page_directory = paging_new_shared(kernel_paging_chunk());
    if (!task->page_directory)
    {
        return -ENOMEM;
    }

    task->registers.ip = PEACHOS_PROGRAM_VIRTUAL_ADDRESS;
    task->registers.ss = USER_DATA_SEGMENT;
    task->registers.cs = USER_CODE_SEGMENT;
    task->registers.esp = PEACHOS_PROGRAM_VIRTUAL_STACK_ADDRESS_START;
    task->registers.flags = EFLAGS_INTERRUPTS | EFLAGS_RESERVED;
    task->process = process;
    task->state = TASK_READY;
    fpu_state_init(&task->fpu);
    return PEACHOS_ALL_OK;
}

struct task* task_new(struct process* process)
{
    struct task* task = kzalloc(sizeof(struct task));
    if (!task)
    {
        return ERROR(-ENOMEM);
    }
    if ((uintptr_t)&task->fpu % 16 != 0)
    {
        panic("task_new: area da FPU desalinhada (%p)", (void*)&task->fpu);
    }

    int res = task_init(task, process);
    if (res < 0)
    {
        kfree(task);
        return ERROR(res);
    }

    if (!task_head)
    {
        task_head = task;
        task_tail = task;
        return task;
    }

    task_tail->next = task;
    task->prev = task_tail;
    task_tail = task;
    return task;
}

/*
 * Remove da lista duplamente encadeada. O original esquecia de atualizar
 * `task->next->prev`, deixando um ponteiro para memória liberada (P02).
 */
static void task_list_remove(struct task* task)
{
    if (task->prev)
    {
        task->prev->next = task->next;
    }
    if (task->next)
    {
        task->next->prev = task->prev;
    }
    if (task == task_head)
    {
        task_head = task->next;
    }
    if (task == task_tail)
    {
        task_tail = task->prev;
    }
    if (task == rr_cursor)
    {
        rr_cursor = task->prev;
    }
    if (task == current_task)
    {
        current_task = NULL;
    }
    task->next = task->prev = NULL;
}

void task_free(struct task* task)
{
    fpu_release(&task->fpu);
    task_list_remove(task);
    paging_free_4gb(task->page_directory);
    kfree(task);
}

int task_switch(struct task* task)
{
    current_task = task;
    paging_switch(task->page_directory);
    fpu_switch(&task->fpu);
    return PEACHOS_ALL_OK;
}

int task_page(void)
{
    user_registers();
    return task_switch(current_task);
}

int task_page_task(struct task* task)
{
    user_registers();
    paging_switch(task->page_directory);
    return PEACHOS_ALL_OK;
}

void task_current_save_state(struct interrupt_frame* frame)
{
    struct task* task = current_task;
    if (!task)
    {
        panic("task_current_save_state: interrupcao do ring 3 sem tarefa atual");
    }

    task->registers.ip = frame->ip;
    task->registers.cs = frame->cs;
    task->registers.flags = frame->flags;
    task->registers.esp = frame->esp;
    task->registers.ss = frame->ss;
    task->registers.eax = frame->eax;
    task->registers.ebp = frame->ebp;
    task->registers.ebx = frame->ebx;
    task->registers.ecx = frame->ecx;
    task->registers.edi = frame->edi;
    task->registers.edx = frame->edx;
    task->registers.esi = frame->esi;
}

bool task_is_runnable(struct task* task)
{
    return task && task->state == TASK_READY;
}

void task_block(struct task* task, enum task_wait reason, uint32_t resume_value)
{
    task->state = TASK_BLOCKED;
    task->wait = reason;
    task->timed = false;
    task->registers.eax = resume_value;
}

void task_block_until(struct task* task, enum task_wait reason, uint32_t resume_value,
                      uint32_t deadline_tick)
{
    task_block(task, reason, resume_value);
    task->timed = true;
    task->wake_tick = deadline_tick;
}

void task_unblock(struct task* task)
{
    task->state = TASK_READY;
    task->wait = WAIT_NONE;
    task->timed = false;
}

void task_wake(struct task* task, uint32_t result)
{
    task_unblock(task);
    task->registers.eax = result;
}

void task_wake_sleepers(void)
{
    uint32_t now = pit_ticks();
    for (struct task* t = task_head; t; t = t->next)
    {
        if (t->state == TASK_BLOCKED && t->timed && (int32_t)(now - t->wake_tick) >= 0)
        {
            task_unblock(t);
        }
    }
}

static struct task* task_pick_next(void)
{
    if (!task_head)
    {
        return NULL;
    }

    struct task* start = (rr_cursor && rr_cursor->next) ? rr_cursor->next : task_head;
    struct task* t = start;
    do
    {
        if (t->state == TASK_READY)
        {
            return t;
        }
        t = t->next ? t->next : task_head;
    } while (t != start);

    return NULL;
}

void task_run_next(void)
{
    for (;;)
    {
        kernel_page();
        process_ensure_init();

        struct task* next = task_pick_next();
        if (next)
        {
            rr_cursor = next;
            task_switch(next);
            user_registers();
            task_return(&next->registers);
        }

        /* Ninguém pronto: dorme até a próxima interrupção (timer, teclado,
         * serial). `sti; hlt` é atômico o bastante: uma interrupção que
         * chegue entre os dois só é atendida depois que o hlt começa. */
        current_task = NULL;
        __asm__ volatile("sti\n\thlt\n\tcli" ::: "memory");
    }
}

#include "keyboard/keyboard.h"
#include "keyboard/classic.h"
#include "task/process.h"
#include "task/task.h"
#include "status.h"
#include "kernel.h"

static struct keyboard* keyboard_list_head = NULL;
static struct keyboard* keyboard_list_last = NULL;

void keyboard_init(void)
{
    keyboard_insert(classic_init());
}

int keyboard_insert(struct keyboard* keyboard)
{
    if (!keyboard->init)
    {
        return -EINVARG;
    }

    if (keyboard_list_last)
    {
        keyboard_list_last->next = keyboard;
    }
    else
    {
        keyboard_list_head = keyboard;
    }
    keyboard_list_last = keyboard;
    return keyboard->init();
}

void keyboard_push(char c)
{
    if (c == 0)
    {
        return;
    }
    if (c == KEY_CTRL_C)
    {
        process_interrupt_foreground();
        return;
    }

    struct process* process = process_foreground();
    if (!process)
    {
        return;
    }

    /* Buffer circular: tail - head = quantidade de teclas guardadas.
     * O original não testava se estava cheio e sobrescrevia (K02). */
    struct keyboard_buffer* kb = &process->keyboard;
    if (kb->tail - kb->head >= PEACHOS_KEYBOARD_BUFFER_SIZE)
    {
        return;
    }
    kb->buffer[kb->tail % PEACHOS_KEYBOARD_BUFFER_SIZE] = c;
    kb->tail++;

    struct task* task = process->task;
    if (task->state == TASK_BLOCKED && task->wait == WAIT_KEYBOARD)
    {
        task_unblock(task);   /* a syscall será reexecutada e achará a tecla */
    }
}

char keyboard_pop(struct process* process)
{
    struct keyboard_buffer* kb = &process->keyboard;
    if (kb->head == kb->tail)
    {
        return 0;
    }
    char c = kb->buffer[kb->head % PEACHOS_KEYBOARD_BUFFER_SIZE];
    kb->head++;
    return c;
}

void keyboard_set_capslock(struct keyboard* keyboard, KEYBOARD_CAPS_LOCK_STATE state)
{
    keyboard->capslock_state = state;
}

KEYBOARD_CAPS_LOCK_STATE keyboard_get_capslock(struct keyboard* keyboard)
{
    return keyboard->capslock_state;
}

#include "isr80h/isr80h.h"
#include "task/task.h"
#include "task/process.h"
#include "task/uaccess.h"
#include "keyboard/keyboard.h"
#include "console/console.h"
#include "status.h"

/* SYS_PRINT(str): copia em pedaços, então aceita strings de qualquer tamanho. */
int isr80h_command_print(struct task* task)
{
    uint32_t ptr;
    SYSCALL_ARG(task, 0, ptr);

    char buf[256];
    for (;;)
    {
        int res = strncpy_from_user(task, buf, (const void*)ptr, sizeof(buf));
        if (res == -ENAMETOOLONG)
        {
            console_write(buf, sizeof(buf) - 1);
            ptr += sizeof(buf) - 1;
            continue;
        }
        if (res < 0)
        {
            return res;
        }
        console_write(buf, (size_t)res);
        return 0;
    }
}

/* SYS_GETKEY(wait): tecla do buffer do processo; com wait, bloqueia até ter. */
int isr80h_command_getkey(struct task* task)
{
    int wait;
    SYSCALL_ARG(task, 0, wait);

    char c = keyboard_pop(task->process);
    if (c || !wait)
    {
        return (unsigned char)c;
    }
    isr80h_block_and_restart(task, WAIT_KEYBOARD);
}

int isr80h_command_putchar(struct task* task)
{
    int c;
    SYSCALL_ARG(task, 0, c);
    console_putchar((char)c);
    return 0;
}

int isr80h_command_clear(struct task* task)
{
    console_clear();
    return 0;
}

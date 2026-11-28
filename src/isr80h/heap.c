#include "isr80h/isr80h.h"
#include "task/task.h"
#include "task/process.h"
#include "task/uaccess.h"

int isr80h_command_malloc(struct task* task)
{
    uint32_t size;
    SYSCALL_ARG(task, 0, size);
    return (int)process_malloc(task->process, size);
}

int isr80h_command_free(struct task* task)
{
    uint32_t ptr;
    SYSCALL_ARG(task, 0, ptr);
    process_free(task->process, (void*)ptr);
    return 0;
}

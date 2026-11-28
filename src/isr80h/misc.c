#include "isr80h/isr80h.h"
#include "task/task.h"
#include "task/process.h"
#include "task/uaccess.h"
#include "memory/heap/kheap.h"
#include "drivers/pit.h"
#include "drivers/power.h"
#include "lib/string.h"
#include "status.h"
#include "config.h"

/* SYS_SUM(a, b): a syscall de teste do curso. */
int isr80h_command_sum(struct task* task)
{
    int a, b;
    SYSCALL_ARG(task, 0, a);
    SYSCALL_ARG(task, 1, b);
    return a + b;
}

int isr80h_command_uptime(struct task* task)
{
    return (int)pit_uptime_ms();
}

int isr80h_command_meminfo(struct task* task)
{
    uint32_t out_ptr;
    SYSCALL_ARG(task, 0, out_ptr);

    struct peachos_meminfo info = {
        .heap_total = (uint32_t)kheap_total_bytes(),
        .heap_used = (uint32_t)kheap_used_bytes(),
        .block_size = PEACHOS_HEAP_BLOCK_SIZE,
        .process_count = (uint32_t)process_count(),
    };
    return copy_to_user(task, (void*)out_ptr, &info, sizeof(info));
}

/* SYS_SLEEP(ms): bloqueia até o timer passar do instante calculado. */
int isr80h_command_sleep(struct task* task)
{
    uint32_t ms;
    SYSCALL_ARG(task, 0, ms);
    if (ms == 0)
    {
        return 0;
    }

    uint32_t ticks = (uint32_t)(((uint64_t)ms * PEACHOS_TIMER_HZ + 999) / 1000);
    task->wake_tick = pit_ticks() + ticks;
    task_block(task, WAIT_SLEEP, 0);
    task_run_next();
}

/* SYS_UNAME(out): identificação do sistema e da ABI. */
int isr80h_command_uname(struct task* task)
{
    uint32_t out_ptr;
    SYSCALL_ARG(task, 0, out_ptr);

    struct peachos_uname info;
    memset(&info, 0, sizeof(info));
    strlcpy(info.sysname, "PeachOS", sizeof(info.sysname));
    strlcpy(info.release, PEACHOS_VERSION, sizeof(info.release));
    strlcpy(info.machine, "i686", sizeof(info.machine));
    info.abi_version = PEACHOS_ABI_VERSION;
    info.syscall_count = SYS_COUNT;
    return copy_to_user(task, (void*)out_ptr, &info, sizeof(info));
}

int isr80h_command_poweroff(struct task* task)
{
    power_off();
}

int isr80h_command_reboot(struct task* task)
{
    power_reboot();
}

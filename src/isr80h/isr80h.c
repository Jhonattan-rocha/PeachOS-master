#include "isr80h/isr80h.h"
#include "idt/idt.h"
#include "task/task.h"
#include "task/process.h"
#include "task/uaccess.h"
#include "fs/pparser.h"
#include "kernel.h"
#include "status.h"
#include "config.h"

static ISR80H_COMMAND isr80h_commands[SYS_COUNT];

void isr80h_register_command(int command_id, ISR80H_COMMAND command)
{
    if (command_id < 0 || command_id >= SYS_COUNT)
    {
        panic("syscall %d fora dos limites", command_id);
    }
    if (isr80h_commands[command_id])
    {
        panic("syscall %d registrada duas vezes", command_id);
    }
    isr80h_commands[command_id] = command;
}

void isr80h_register_commands(void)
{
    isr80h_register_command(SYS_SUM, isr80h_command_sum);
    isr80h_register_command(SYS_PRINT, isr80h_command_print);
    isr80h_register_command(SYS_GETKEY, isr80h_command_getkey);
    isr80h_register_command(SYS_PUTCHAR, isr80h_command_putchar);
    isr80h_register_command(SYS_MALLOC, isr80h_command_malloc);
    isr80h_register_command(SYS_FREE, isr80h_command_free);
    isr80h_register_command(SYS_EXEC, isr80h_command_exec);
    isr80h_register_command(SYS_SYSTEM, isr80h_command_system);
    isr80h_register_command(SYS_GET_ARGS, isr80h_command_get_args);
    isr80h_register_command(SYS_EXIT, isr80h_command_exit);
    isr80h_register_command(SYS_OPEN, isr80h_command_open);
    isr80h_register_command(SYS_READ, isr80h_command_read);
    isr80h_register_command(SYS_WRITE, isr80h_command_write);
    isr80h_register_command(SYS_CLOSE, isr80h_command_close);
    isr80h_register_command(SYS_SEEK, isr80h_command_seek);
    isr80h_register_command(SYS_FSTAT, isr80h_command_fstat);
    isr80h_register_command(SYS_STAT, isr80h_command_stat);
    isr80h_register_command(SYS_READDIR, isr80h_command_readdir);
    isr80h_register_command(SYS_MKDIR, isr80h_command_mkdir);
    isr80h_register_command(SYS_UNLINK, isr80h_command_unlink);
    isr80h_register_command(SYS_CHDIR, isr80h_command_chdir);
    isr80h_register_command(SYS_GETCWD, isr80h_command_getcwd);
    isr80h_register_command(SYS_CLEAR, isr80h_command_clear);
    isr80h_register_command(SYS_SLEEP, isr80h_command_sleep);
    isr80h_register_command(SYS_UPTIME, isr80h_command_uptime);
    isr80h_register_command(SYS_MEMINFO, isr80h_command_meminfo);
    isr80h_register_command(SYS_PROCINFO, isr80h_command_procinfo);
    isr80h_register_command(SYS_KILL, isr80h_command_kill);
    isr80h_register_command(SYS_GETPID, isr80h_command_getpid);
    isr80h_register_command(SYS_POWEROFF, isr80h_command_poweroff);
    isr80h_register_command(SYS_REBOOT, isr80h_command_reboot);
    isr80h_register_command(SYS_SBRK, isr80h_command_sbrk);
    isr80h_register_command(SYS_RENAME, isr80h_command_rename);
    isr80h_register_command(SYS_UNAME, isr80h_command_uname);
    isr80h_register_command(SYS_DISKINFO, isr80h_command_diskinfo);
    isr80h_register_command(SYS_SOCKET, isr80h_command_socket);
    isr80h_register_command(SYS_BIND, isr80h_command_bind);
    isr80h_register_command(SYS_CONNECT, isr80h_command_connect);
    isr80h_register_command(SYS_SENDTO, isr80h_command_sendto);
    isr80h_register_command(SYS_RECVFROM, isr80h_command_recvfrom);
    isr80h_register_command(SYS_SETSOCKOPT, isr80h_command_setsockopt);
    isr80h_register_command(SYS_GETSOCKNAME, isr80h_command_getsockname);
    isr80h_register_command(SYS_NETINFO, isr80h_command_netinfo);

    for (int i = 0; i < SYS_COUNT; i++)
    {
        if (!isr80h_commands[i])
        {
            panic("syscall %d sem tratador", i);
        }
    }
}

int isr80h_handle_command(int command, struct interrupt_frame* frame)
{
    if (command < 0 || command >= SYS_COUNT)
    {
        return -EINVARG;
    }
    return isr80h_commands[command](task_current());
}

void isr80h_block_and_restart(struct task* task, int wait_reason)
{
    task->registers.ip -= 2;   /* volta para a instrução `int 0x80` (CD 80) */
    task_block(task, (enum task_wait)wait_reason, task->registers.eax);
    task_run_next();
}

void isr80h_block_and_restart_until(struct task* task, int wait_reason, uint32_t deadline_tick)
{
    task->registers.ip -= 2;
    task_block_until(task, (enum task_wait)wait_reason, task->registers.eax, deadline_tick);
    task_run_next();
}

int isr80h_user_path(struct task* task, uint32_t user_ptr, char* out)
{
    char raw[PEACHOS_MAX_PATH];
    int res = strncpy_from_user(task, raw, (const void*)user_ptr, sizeof(raw));
    if (res < 0)
    {
        return res;
    }
    return path_normalize(task->process->cwd, raw, out, PEACHOS_MAX_PATH);
}

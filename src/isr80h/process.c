#include "isr80h/isr80h.h"
#include "task/task.h"
#include "task/process.h"
#include "task/uaccess.h"
#include "fs/pparser.h"
#include "memory/heap/kheap.h"
#include "lib/string.h"
#include "lib/printf.h"
#include "status.h"
#include "config.h"

/*
 * Converte o nome digitado no caminho do executável:
 *   "hello"          → "0:/BIN/hello.elf"
 *   "hello.elf"      → "0:/BIN/hello.elf"
 *   "./prog.elf"     → relativo ao diretório atual
 *   "0:/X/prog.elf"  → como está
 */
static int resolve_program(struct process* process, const char* name, char* out)
{
    if (strchr(name, '/') || strchr(name, ':'))
    {
        return path_normalize(process->cwd, name, out, PEACHOS_MAX_PATH);
    }

    const char* ext = strchr(name, '.') ? "" : ".elf";
    int n = snprintf(out, PEACHOS_MAX_PATH, "0:/BIN/%s%s", name, ext);
    return n < PEACHOS_MAX_PATH ? PEACHOS_ALL_OK : -ENAMETOOLONG;
}

static int start_program(struct task* task, int argc, char argv[][PEACHOS_MAX_ARGUMENT], struct process** out)
{
    char path[PEACHOS_MAX_PATH];
    int res = resolve_program(task->process, argv[0], path);
    if (res < 0)
    {
        return res;
    }

    struct process* child;
    res = process_load(path, task->process, &child);
    if (res < 0)
    {
        return res;
    }

    res = process_inject_arguments(child, argc, argv);
    if (res < 0)
    {
        process_exit(child, res);
        return res;
    }

    *out = child;
    return PEACHOS_ALL_OK;
}

/* SYS_EXEC(path): inicia um programa em segundo plano; devolve o pid. */
int isr80h_command_exec(struct task* task)
{
    uint32_t path_ptr;
    SYSCALL_ARG(task, 0, path_ptr);

    char argv[1][PEACHOS_MAX_ARGUMENT];
    int res = strncpy_from_user(task, argv[0], (const void*)path_ptr, sizeof(argv[0]));
    if (res < 0)
    {
        return res;
    }

    struct process* child;
    res = start_program(task, 1, argv, &child);
    return res < 0 ? res : child->id;
}

/*
 * SYS_SYSTEM(args, flags): executa um comando. `args` é uma lista
 * encadeada que mora na memória do PROGRAMA; cada nó é copiado com
 * copy_from_user (o original seguia os ponteiros do usuário direto, P07).
 *
 * Em primeiro plano, o chamador fica BLOQUEADO até o filho terminar e
 * recebe o código de saída dele como retorno. O original deixava o shell
 * rodando junto, em busy-wait, e o retorno era o número da syscall (P04).
 */
int isr80h_command_system(struct task* task)
{
    uint32_t node_ptr;
    uint32_t flags;
    SYSCALL_ARG(task, 0, node_ptr);
    SYSCALL_ARG(task, 1, flags);

    /* 16 × 256 bytes: grande demais para a pilha do kernel (16 KiB). */
    char (*argv)[PEACHOS_MAX_ARGUMENT] = kmalloc(PEACHOS_MAX_ARGUMENTS * PEACHOS_MAX_ARGUMENT);
    if (!argv)
    {
        return -ENOMEM;
    }

    int argc = 0;
    int res = PEACHOS_ALL_OK;
    while (node_ptr && argc < PEACHOS_MAX_ARGUMENTS)
    {
        struct command_argument node;
        res = copy_from_user(task, &node, (const void*)node_ptr, sizeof(node));
        if (res < 0)
        {
            break;
        }
        node.argument[sizeof(node.argument) - 1] = '\0';
        strlcpy(argv[argc++], node.argument, sizeof(argv[0]));
        node_ptr = (uint32_t)node.next;
    }
    if (res == PEACHOS_ALL_OK && (argc == 0 || argv[0][0] == '\0'))
    {
        res = -EINVARG;
    }

    struct process* child = NULL;
    if (res == PEACHOS_ALL_OK)
    {
        res = start_program(task, argc, argv, &child);   /* copia argv para o filho */
    }
    kfree(argv);
    if (res < 0)
    {
        return res;
    }

    if (flags & PEACHOS_SYSTEM_BACKGROUND)
    {
        return child->id;
    }

    process_set_foreground(child);
    task->wait_pid = child->id;
    task_block(task, WAIT_CHILD, 0);
    task_run_next();
}

int isr80h_command_get_args(struct task* task)
{
    uint32_t out_ptr;
    SYSCALL_ARG(task, 0, out_ptr);
    return copy_to_user(task, (void*)out_ptr, &task->process->arguments, sizeof(struct process_arguments));
}

int isr80h_command_exit(struct task* task)
{
    int code;
    SYSCALL_ARG(task, 0, code);
    /* Como no Unix, só os 8 bits baixos contam: 0–255. Assim um retorno
     * negativo de SYS_SYSTEM sempre significa "não conseguiu executar". */
    process_exit(task->process, code & 0xFF);
    task_run_next();
}

/* SYS_PROCINFO(slot, out): 1 se há processo no slot, 0 se vazio, erro no fim. */
int isr80h_command_procinfo(struct task* task)
{
    int slot;
    uint32_t out_ptr;
    SYSCALL_ARG(task, 0, slot);
    SYSCALL_ARG(task, 1, out_ptr);

    if (slot < 0 || slot >= PEACHOS_MAX_PROCESSES)
    {
        return -EINVARG;
    }
    struct process* process = process_get(slot);
    if (!process)
    {
        return 0;
    }

    struct peachos_procinfo info;
    memset(&info, 0, sizeof(info));
    info.pid = process->id;
    info.parent = process->parent ? process->parent->id : -1;
    info.state = process->task->state == TASK_READY ? PEACHOS_PROC_READY : PEACHOS_PROC_BLOCKED;
    info.memory = process_memory_usage(process);
    strlcpy(info.name, path_basename(process->filename), sizeof(info.name));

    int res = copy_to_user(task, (void*)out_ptr, &info, sizeof(info));
    return res < 0 ? res : 1;
}

int isr80h_command_kill(struct task* task)
{
    int pid;
    SYSCALL_ARG(task, 0, pid);
    return process_kill(pid);
}

int isr80h_command_getpid(struct task* task)
{
    return task->process->id;
}

#include "task/process.h"
#include "task/task.h"
#include "loader/formats/elfloader.h"
#include "fs/file.h"
#include "net/socket.h"
#include "memory/heap/kheap.h"
#include "memory/paging/paging.h"
#include "console/console.h"
#include "kernel.h"
#include "status.h"
#include "lib/string.h"

static struct process* processes[PEACHOS_MAX_PROCESSES];
static struct process* foreground = NULL;

/* Exit code de quem foi encerrado por Ctrl+C (convenção do Unix: 128+SIGINT). */
#define EXIT_INTERRUPTED 130

struct process* process_current(void)
{
    struct task* task = task_current();
    return task ? task->process : NULL;
}

struct process* process_get(int process_id)
{
    if (process_id < 0 || process_id >= PEACHOS_MAX_PROCESSES)
    {
        return NULL;
    }
    return processes[process_id];
}

static bool process_alive(struct process* process)
{
    for (int i = 0; i < PEACHOS_MAX_PROCESSES; i++)
    {
        if (processes[i] && processes[i] == process)
        {
            return true;
        }
    }
    return false;
}

int process_count(void)
{
    int count = 0;
    for (int i = 0; i < PEACHOS_MAX_PROCESSES; i++)
    {
        count += processes[i] != NULL;
    }
    return count;
}

/* ---------------------------------------------------------------------------
 * Memória do processo
 * ------------------------------------------------------------------------- */

static int process_find_free_allocation_index(struct process* process)
{
    for (int i = 0; i < PEACHOS_MAX_PROGRAM_ALLOCATIONS; i++)
    {
        if (!process->allocations[i].ptr)
        {
            return i;
        }
    }
    return -ENOMEM;
}

/*
 * malloc do usuário: memória do heap do kernel, mapeada em identidade no
 * diretório do processo com permissão de usuário (o endereço que o
 * programa recebe é o mesmo endereço físico).
 */
void* process_malloc(struct process* process, size_t size)
{
    int index = process_find_free_allocation_index(process);
    if (index < 0 || size == 0)
    {
        return NULL;
    }

    void* ptr = kzalloc(size);
    if (!ptr)
    {
        return NULL;
    }

    int res = paging_map_to(process->task->page_directory, ptr, ptr,
                            paging_align_address((uint8_t*)ptr + size),
                            PAGING_IS_WRITEABLE | PAGING_IS_PRESENT | PAGING_ACCESS_FROM_ALL);
    if (res < 0)
    {
        kfree(ptr);
        return NULL;
    }

    process->allocations[index].ptr = ptr;
    process->allocations[index].size = size;
    return ptr;
}

void process_free(struct process* process, void* ptr)
{
    for (int i = 0; i < PEACHOS_MAX_PROGRAM_ALLOCATIONS; i++)
    {
        struct process_allocation* a = &process->allocations[i];
        if (!ptr || a->ptr != ptr)
        {
            continue;
        }

        /* Volta ao mapeamento do kernel: identidade, só supervisor. Assim
         * o programa não enxerga a memória depois de liberá-la. */
        paging_map_to(process->task->page_directory, a->ptr, a->ptr,
                      paging_align_address((uint8_t*)a->ptr + a->size),
                      PAGING_IS_WRITEABLE | PAGING_IS_PRESENT);
        kfree(a->ptr);
        a->ptr = NULL;
        a->size = 0;
        return;
    }
    /* Ponteiro que não é deste processo: ignora (não é erro fatal). */
}

/* ---------------------------------------------------------------------------
 * Heap de usuário (SYS_SBRK)
 *
 * A região [PEACHOS_USER_HEAP_START, heap_break) é do processo. Cada página
 * dela é um bloco de 4 KiB do heap do kernel, mapeado com permissão de
 * usuário. Para liberar, basta percorrer a região: a tabela de páginas do
 * processo diz qual página física está em cada endereço.
 * ------------------------------------------------------------------------- */

#define USER_HEAP_FLAGS (PAGING_IS_PRESENT | PAGING_IS_WRITEABLE | PAGING_ACCESS_FROM_ALL)

static void process_heap_release_page(struct process* process, uint32_t vaddr)
{
    uint32_t* directory = paging_4gb_chunk_get_directory(process->task->page_directory);
    uint32_t entry = paging_get(directory, (void*)vaddr);
    if (entry & PAGING_ACCESS_FROM_ALL)
    {
        kfree((void*)(entry & ~(PAGING_PAGE_SIZE - 1)));
        /* volta ao mapeamento do kernel: identidade, só supervisor */
        paging_set(process->task->page_directory, (void*)vaddr,
                   vaddr | PAGING_IS_PRESENT | PAGING_IS_WRITEABLE);
    }
}

static void process_heap_release_range(struct process* process, uint32_t from, uint32_t to)
{
    for (uint32_t vaddr = from; vaddr < to; vaddr += PAGING_PAGE_SIZE)
    {
        process_heap_release_page(process, vaddr);
    }
}

int process_sbrk(struct process* process, int32_t increment, uint32_t* old_break)
{
    uint32_t old = process->heap_break;
    int64_t target = (int64_t)old + increment;
    if (target < PEACHOS_USER_HEAP_START)
    {
        return -EINVARG;
    }
    if (target > PEACHOS_USER_HEAP_START + PEACHOS_USER_HEAP_MAX)
    {
        return -ENOMEM;
    }

    uint32_t old_end = ALIGN_UP(old, PAGING_PAGE_SIZE);
    uint32_t new_end = ALIGN_UP((uint32_t)target, PAGING_PAGE_SIZE);

    for (uint32_t vaddr = old_end; vaddr < new_end; vaddr += PAGING_PAGE_SIZE)
    {
        void* page = kzalloc(PAGING_PAGE_SIZE);
        int res = page ? paging_map(process->task->page_directory, (void*)vaddr, page, USER_HEAP_FLAGS)
                       : -ENOMEM;
        if (res < 0)
        {
            kfree(page);
            process_heap_release_range(process, old_end, vaddr);   /* desfaz o que cresceu */
            return -ENOMEM;
        }
    }
    process_heap_release_range(process, new_end, old_end);         /* encolheu */

    process->heap_break = (uint32_t)target;
    *old_break = old;
    return PEACHOS_ALL_OK;
}

uint32_t process_memory_usage(struct process* process)
{
    uint32_t total = (uint32_t)kheap_allocation_size(process) + PEACHOS_USER_PROGRAM_STACK_SIZE;
    total += ALIGN_UP(process->heap_break, PAGING_PAGE_SIZE) - PEACHOS_USER_HEAP_START;
    if (process->elf)
    {
        for (int i = 0; i < process->elf->segment_count; i++)
        {
            total += process->elf->segments[i].size;
        }
    }
    for (int i = 0; i < PEACHOS_MAX_PROGRAM_ALLOCATIONS; i++)
    {
        if (process->allocations[i].ptr)
        {
            total += (uint32_t)kheap_allocation_size(process->allocations[i].ptr);
        }
    }
    return total;
}

/* ---------------------------------------------------------------------------
 * Arquivos
 * ------------------------------------------------------------------------- */

int process_fd_install(struct process* process, int vfs_fd)
{
    for (int fd = 0; fd < PEACHOS_MAX_PROCESS_FILES; fd++)
    {
        if (process->files[fd] == PROCESS_FD_FREE)
        {
            process->files[fd] = vfs_fd;
            return fd;
        }
    }
    return -EMFILE;
}

int process_fd_get(struct process* process, int fd)
{
    if (fd < 0 || fd >= PEACHOS_MAX_PROCESS_FILES || process->files[fd] == PROCESS_FD_FREE)
    {
        return -EBADF;
    }
    return process->files[fd];
}

int process_fd_close(struct process* process, int fd)
{
    int target = process_fd_get(process, fd);
    if (target < 0)
    {
        return target;
    }
    process->files[fd] = PROCESS_FD_FREE;
    if (target == PROCESS_FD_CONSOLE)
    {
        return PEACHOS_ALL_OK;
    }
    if (process_fd_is_socket(target))
    {
        return socket_close(process_fd_socket_index(target));
    }
    return vfs_close(target);
}

/* ---------------------------------------------------------------------------
 * Argumentos
 * ------------------------------------------------------------------------- */

/*
 * Monta argv numa única alocação do processo:
 *
 *   [ argv[0] | argv[1] | ... | NULL | "texto0\0" | "texto1\0" | ... ]
 *
 * Como a memória do malloc do processo é mapeada em identidade, os
 * ponteiros gravados aqui valem tanto no kernel quanto no programa.
 */
int process_inject_arguments(struct process* process, int argc, char argv[][PEACHOS_MAX_ARGUMENT])
{
    if (argc <= 0 || argc > PEACHOS_MAX_ARGUMENTS)
    {
        return -EINVARG;
    }

    size_t size = (size_t)(argc + 1) * sizeof(char*);
    for (int i = 0; i < argc; i++)
    {
        size += strlen(argv[i]) + 1;
    }

    char** block = process_malloc(process, size);
    if (!block)
    {
        return -ENOMEM;
    }

    char* text = (char*)(block + argc + 1);
    for (int i = 0; i < argc; i++)
    {
        size_t len = strlen(argv[i]) + 1;
        memcpy(text, argv[i], len);
        block[i] = text;
        text += len;
    }
    block[argc] = NULL;

    process->arguments.argc = argc;
    process->arguments.argv = block;
    return PEACHOS_ALL_OK;
}

void process_get_arguments(struct process* process, int* argc, char*** argv)
{
    *argc = process->arguments.argc;
    *argv = process->arguments.argv;
}

/* ---------------------------------------------------------------------------
 * Carga
 * ------------------------------------------------------------------------- */

static int process_map_memory(struct process* process)
{
    struct paging_4gb_chunk* dir = process->task->page_directory;

    for (int i = 0; i < process->elf->segment_count; i++)
    {
        struct elf_segment* seg = &process->elf->segments[i];
        int flags = PAGING_IS_PRESENT | PAGING_ACCESS_FROM_ALL;
        if (seg->flags & PF_W)
        {
            flags |= PAGING_IS_WRITEABLE;
        }
        int res = paging_map_to(dir, (void*)seg->vaddr, seg->phys,
                                (uint8_t*)seg->phys + seg->size, flags);
        if (res < 0)
        {
            return res;
        }
    }

    return paging_map_to(dir, (void*)PEACHOS_PROGRAM_VIRTUAL_STACK_ADDRESS_END, process->stack,
                         (uint8_t*)process->stack + PEACHOS_USER_PROGRAM_STACK_SIZE,
                         PAGING_IS_PRESENT | PAGING_ACCESS_FROM_ALL | PAGING_IS_WRITEABLE);
}

static void process_free_resources(struct process* process)
{
    for (int fd = 0; fd < PEACHOS_MAX_PROCESS_FILES; fd++)
    {
        if (process->files[fd] != PROCESS_FD_FREE)
        {
            process_fd_close(process, fd);
        }
    }

    if (process->task)
    {
        process_heap_release_range(process, PEACHOS_USER_HEAP_START,
                                   ALIGN_UP(process->heap_break, PAGING_PAGE_SIZE));
        for (int i = 0; i < PEACHOS_MAX_PROGRAM_ALLOCATIONS; i++)
        {
            if (process->allocations[i].ptr)
            {
                process_free(process, process->allocations[i].ptr);
            }
        }
        task_free(process->task);
        process->task = NULL;
    }

    elf_close(process->elf);
    kfree(process->stack);
    kfree(process);
}

int process_load(const char* filename, struct process* parent, struct process** out)
{
    int slot = -1;
    for (int i = 0; i < PEACHOS_MAX_PROCESSES; i++)
    {
        if (!processes[i])
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
    {
        return -EISTKN;
    }

    /* Inicializado: o original lia `_process` sem valor no caminho de erro (P03). */
    struct process* process = kzalloc(sizeof(struct process));
    if (!process)
    {
        return -ENOMEM;
    }

    int res = elf_load(filename, &process->elf);
    if (res == PEACHOS_ALL_OK)
    {
        process->stack = kzalloc(PEACHOS_USER_PROGRAM_STACK_SIZE);
        res = process->stack ? PEACHOS_ALL_OK : -ENOMEM;
    }

    if (res == PEACHOS_ALL_OK)
    {
        strlcpy(process->filename, filename, sizeof(process->filename));
        strlcpy(process->cwd, parent ? parent->cwd : "0:/", sizeof(process->cwd));
        process->id = (uint16_t)slot;
        process->parent = parent;
        process->heap_break = PEACHOS_USER_HEAP_START;
        process->files[PEACHOS_STDIN] = PROCESS_FD_CONSOLE;
        process->files[PEACHOS_STDOUT] = PROCESS_FD_CONSOLE;
        process->files[PEACHOS_STDERR] = PROCESS_FD_CONSOLE;

        struct task* task = task_new(process);
        if (ISERR(task))   /* o original testava ERROR_I(task) == 0 (P03) */
        {
            res = ERROR_I(task);
        }
        else
        {
            process->task = task;
            task->registers.ip = process->elf->entry;
            res = process_map_memory(process);
        }
    }

    if (res < 0)
    {
        process_free_resources(process);
        return res;
    }

    processes[slot] = process;
    *out = process;
    return PEACHOS_ALL_OK;
}

/* ---------------------------------------------------------------------------
 * Fim de processo
 * ------------------------------------------------------------------------- */

void process_exit(struct process* process, int code)
{
    processes[process->id] = NULL;

    struct process* parent = process->parent;
    if (parent && !process_alive(parent))
    {
        parent = NULL;
    }

    if (parent && parent->task->state == TASK_BLOCKED &&
        parent->task->wait == WAIT_CHILD && parent->task->wait_pid == process->id)
    {
        task_wake(parent->task, (uint32_t)code);
    }

    if (foreground == process)
    {
        foreground = parent;
    }

    /* Filhos órfãos continuam rodando, mas sem pai para notificar. */
    for (int i = 0; i < PEACHOS_MAX_PROCESSES; i++)
    {
        if (processes[i] && processes[i]->parent == process)
        {
            processes[i]->parent = NULL;
        }
    }

    process_free_resources(process);
}

int process_kill(int pid)
{
    struct process* process = process_get(pid);
    if (!process)
    {
        return -ESRCH;
    }
    if (process->is_init)
    {
        return -EPERM;
    }
    process_exit(process, EXIT_INTERRUPTED);
    return PEACHOS_ALL_OK;
}

struct process* process_foreground(void)
{
    return foreground;
}

void process_set_foreground(struct process* process)
{
    foreground = process;
}

void process_interrupt_foreground(void)
{
    struct process* fg = foreground;
    if (!fg || fg->is_init)
    {
        return;
    }
    kprintf_color(0x0E, "^C\n");
    process_exit(fg, EXIT_INTERRUPTED);
}

void process_ensure_init(void)
{
    for (int i = 0; i < PEACHOS_MAX_PROCESSES; i++)
    {
        if (processes[i] && processes[i]->is_init)
        {
            return;
        }
    }

    struct process* init;
    int res = process_load(PEACHOS_INIT_PROGRAM, NULL, &init);
    if (res < 0)
    {
        panic("nao foi possivel carregar %s: %s", PEACHOS_INIT_PROGRAM, peachos_strerror(res));
    }

    char argv[1][PEACHOS_MAX_ARGUMENT];
    strlcpy(argv[0], path_basename(PEACHOS_INIT_PROGRAM), sizeof(argv[0]));
    process_inject_arguments(init, 1, argv);

    init->is_init = true;
    foreground = init;
}

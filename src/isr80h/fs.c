#include "isr80h/isr80h.h"
#include "task/task.h"
#include "task/process.h"
#include "task/uaccess.h"
#include "keyboard/keyboard.h"
#include "console/console.h"
#include "fs/file.h"
#include "lib/string.h"
#include "status.h"
#include "config.h"

/* Os dados passam por um buffer do kernel em pedaços deste tamanho. */
#define IO_CHUNK 512
#define KEY_EOF 0x04   /* Ctrl+D */

/* Um arquivo da VFS (e não o console nem um socket)? */
static bool is_vfs(int target)
{
    return target != PROCESS_FD_CONSOLE && !process_fd_is_socket(target);
}

/* SYS_OPEN(path, mode) → fd do processo */
int isr80h_command_open(struct task* task)
{
    uint32_t path_ptr, mode_ptr;
    SYSCALL_ARG(task, 0, path_ptr);
    SYSCALL_ARG(task, 1, mode_ptr);

    char path[PEACHOS_MAX_PATH];
    char mode[4];
    int res = isr80h_user_path(task, path_ptr, path);
    if (res == PEACHOS_ALL_OK)
    {
        res = strncpy_from_user(task, mode, (const void*)mode_ptr, sizeof(mode));
    }
    if (res < 0)
    {
        return res;
    }

    int vfs_fd = vfs_open(path, mode);
    if (vfs_fd < 0)
    {
        return vfs_fd;
    }

    int fd = process_fd_install(task->process, vfs_fd);
    if (fd < 0)
    {
        vfs_close(vfs_fd);
    }
    return fd;
}

/* Lê do teclado: o que houver no buffer; se vazio, bloqueia. */
static int read_console(struct task* task, uint32_t buf_ptr, uint32_t size)
{
    char data[IO_CHUNK];
    uint32_t n = 0;
    while (n < size && n < sizeof(data))
    {
        char c = keyboard_pop(task->process);
        if (!c)
        {
            break;
        }
        if (c == KEY_EOF)
        {
            return (int)n;
        }
        data[n++] = c;
        if (c == '\n')
        {
            break;
        }
    }

    if (n == 0)
    {
        isr80h_block_and_restart(task, WAIT_KEYBOARD);
    }
    int res = copy_to_user(task, (void*)buf_ptr, data, n);
    return res < 0 ? res : (int)n;
}

int isr80h_command_read(struct task* task)
{
    int fd;
    uint32_t buf_ptr, size;
    SYSCALL_ARG(task, 0, fd);
    SYSCALL_ARG(task, 1, buf_ptr);
    SYSCALL_ARG(task, 2, size);

    int target = process_fd_get(task->process, fd);
    if (target < 0)
    {
        return target;
    }
    if (target == PROCESS_FD_CONSOLE)
    {
        return read_console(task, buf_ptr, size);
    }
    if (process_fd_is_socket(target))
    {
        return isr80h_socket_read(task, process_fd_socket_index(target), buf_ptr, size);
    }

    char chunk[IO_CHUNK];
    uint32_t total = 0;
    while (total < size)
    {
        uint32_t want = size - total < IO_CHUNK ? size - total : IO_CHUNK;
        int got = vfs_read(target, chunk, want);
        if (got < 0)
        {
            return total ? (int)total : got;
        }
        int res = copy_to_user(task, (void*)(buf_ptr + total), chunk, (size_t)got);
        if (res < 0)
        {
            return res;
        }
        total += (uint32_t)got;
        if ((uint32_t)got < want)
        {
            break;   /* fim do arquivo */
        }
    }
    return (int)total;
}

int isr80h_command_write(struct task* task)
{
    int fd;
    uint32_t buf_ptr, size;
    SYSCALL_ARG(task, 0, fd);
    SYSCALL_ARG(task, 1, buf_ptr);
    SYSCALL_ARG(task, 2, size);

    int target = process_fd_get(task->process, fd);
    if (target < 0)
    {
        return target;
    }
    if (process_fd_is_socket(target))
    {
        return isr80h_socket_write(task, process_fd_socket_index(target), buf_ptr, size);
    }

    char chunk[IO_CHUNK];
    uint32_t total = 0;
    while (total < size)
    {
        uint32_t want = size - total < IO_CHUNK ? size - total : IO_CHUNK;
        int res = copy_from_user(task, chunk, (const void*)(buf_ptr + total), want);
        if (res < 0)
        {
            return total ? (int)total : res;
        }

        if (target == PROCESS_FD_CONSOLE)
        {
            console_write(chunk, want);
            res = (int)want;
        }
        else
        {
            res = vfs_write(target, chunk, want);
        }
        if (res < 0)
        {
            return total ? (int)total : res;
        }
        total += (uint32_t)res;
        if ((uint32_t)res < want)
        {
            break;
        }
    }
    return (int)total;
}

int isr80h_command_close(struct task* task)
{
    int fd;
    SYSCALL_ARG(task, 0, fd);
    return process_fd_close(task->process, fd);
}

int isr80h_command_seek(struct task* task)
{
    int fd, offset, whence;
    SYSCALL_ARG(task, 0, fd);
    SYSCALL_ARG(task, 1, offset);
    SYSCALL_ARG(task, 2, whence);

    int target = process_fd_get(task->process, fd);
    if (target < 0)
    {
        return target;
    }
    if (!is_vfs(target))
    {
        return -ESEEK;   /* console e socket são fluxos: não há posição */
    }
    return vfs_seek(target, offset, (FILE_SEEK_MODE)whence);
}

int isr80h_command_fstat(struct task* task)
{
    int fd;
    uint32_t out_ptr;
    SYSCALL_ARG(task, 0, fd);
    SYSCALL_ARG(task, 1, out_ptr);

    int target = process_fd_get(task->process, fd);
    if (target < 0)
    {
        return target;
    }

    struct peachos_stat stat;
    memset(&stat, 0, sizeof(stat));
    if (is_vfs(target))
    {
        int res = vfs_stat(target, &stat);
        if (res < 0)
        {
            return res;
        }
    }
    return copy_to_user(task, (void*)out_ptr, &stat, sizeof(stat));
}

int isr80h_command_stat(struct task* task)
{
    uint32_t path_ptr, out_ptr;
    SYSCALL_ARG(task, 0, path_ptr);
    SYSCALL_ARG(task, 1, out_ptr);

    char path[PEACHOS_MAX_PATH];
    int res = isr80h_user_path(task, path_ptr, path);
    if (res < 0)
    {
        return res;
    }

    struct peachos_stat stat;
    res = vfs_stat_path(path, &stat);
    if (res < 0)
    {
        return res;
    }
    return copy_to_user(task, (void*)out_ptr, &stat, sizeof(stat));
}

/* SYS_READDIR(fd, out): copia UMA entrada por chamada para o usuário.
 * Substitui o ls_v2, que montava 6,9 KiB na pilha do kernel (P08). */
int isr80h_command_readdir(struct task* task)
{
    int fd;
    uint32_t out_ptr;
    SYSCALL_ARG(task, 0, fd);
    SYSCALL_ARG(task, 1, out_ptr);

    int target = process_fd_get(task->process, fd);
    if (target < 0)
    {
        return target;
    }
    if (!is_vfs(target))
    {
        return -ENOTDIR;
    }

    struct peachos_dirent entry;
    int res = vfs_readdir(target, &entry);
    if (res <= 0)
    {
        return res;
    }
    res = copy_to_user(task, (void*)out_ptr, &entry, sizeof(entry));
    return res < 0 ? res : 1;
}

int isr80h_command_mkdir(struct task* task)
{
    uint32_t path_ptr;
    SYSCALL_ARG(task, 0, path_ptr);

    char path[PEACHOS_MAX_PATH];
    int res = isr80h_user_path(task, path_ptr, path);
    return res < 0 ? res : vfs_mkdir(path);
}

int isr80h_command_unlink(struct task* task)
{
    uint32_t path_ptr;
    SYSCALL_ARG(task, 0, path_ptr);

    char path[PEACHOS_MAX_PATH];
    int res = isr80h_user_path(task, path_ptr, path);
    return res < 0 ? res : vfs_unlink(path);
}

/* SYS_RENAME(from, to): renomeia ou move, no mesmo disco. */
int isr80h_command_rename(struct task* task)
{
    uint32_t from_ptr, to_ptr;
    SYSCALL_ARG(task, 0, from_ptr);
    SYSCALL_ARG(task, 1, to_ptr);

    char from[PEACHOS_MAX_PATH];
    char to[PEACHOS_MAX_PATH];
    int res = isr80h_user_path(task, from_ptr, from);
    if (res == PEACHOS_ALL_OK)
    {
        res = isr80h_user_path(task, to_ptr, to);
    }
    return res < 0 ? res : vfs_rename(from, to);
}

int isr80h_command_chdir(struct task* task)
{
    uint32_t path_ptr;
    SYSCALL_ARG(task, 0, path_ptr);

    char path[PEACHOS_MAX_PATH];
    int res = isr80h_user_path(task, path_ptr, path);
    if (res < 0)
    {
        return res;
    }

    struct peachos_stat stat;
    res = vfs_stat_path(path, &stat);
    if (res < 0)
    {
        return res;
    }
    if (!(stat.flags & PEACHOS_STAT_DIRECTORY))
    {
        return -ENOTDIR;
    }
    strlcpy(task->process->cwd, path, sizeof(task->process->cwd));
    return 0;
}

int isr80h_command_getcwd(struct task* task)
{
    uint32_t buf_ptr, size;
    SYSCALL_ARG(task, 0, buf_ptr);
    SYSCALL_ARG(task, 1, size);

    size_t len = strlen(task->process->cwd) + 1;
    if (size < len)
    {
        return -ENAMETOOLONG;
    }
    return copy_to_user(task, (void*)buf_ptr, task->process->cwd, len);
}

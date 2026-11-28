#include "task/uaccess.h"
#include "task/task.h"
#include "memory/paging/paging.h"
#include "lib/string.h"
#include "status.h"
#include <stdbool.h>

/* Endereço físico de `uaddr` se a página permitir o acesso pedido. */
static int user_translate(struct task* task, uint32_t uaddr, bool write, uint8_t** phys)
{
    uint32_t required = PAGING_IS_PRESENT | PAGING_ACCESS_FROM_ALL;
    if (write)
    {
        required |= PAGING_IS_WRITEABLE;
    }

    uint32_t* directory = paging_4gb_chunk_get_directory(task->page_directory);
    uint32_t pde = directory[uaddr >> 22];
    uint32_t pte = paging_get(directory, (void*)(uaddr & ~(PAGING_PAGE_SIZE - 1)));
    if ((pde & required) != required || (pte & required) != required)
    {
        return -EFAULT;
    }

    *phys = (uint8_t*)((pte & ~(PAGING_PAGE_SIZE - 1)) | (uaddr & (PAGING_PAGE_SIZE - 1)));
    return PEACHOS_ALL_OK;
}

static int user_copy(struct task* task, uint8_t* kbuf, uint32_t uaddr, size_t n, bool to_user)
{
    if (n && uaddr + n - 1 < uaddr)
    {
        return -EFAULT;   /* dá a volta no espaço de 32 bits */
    }

    while (n > 0)
    {
        size_t in_page = PAGING_PAGE_SIZE - (uaddr % PAGING_PAGE_SIZE);
        size_t chunk = n < in_page ? n : in_page;

        uint8_t* phys;
        int res = user_translate(task, uaddr, to_user, &phys);
        if (res < 0)
        {
            return res;
        }

        if (to_user)
        {
            memcpy(phys, kbuf, chunk);
        }
        else
        {
            memcpy(kbuf, phys, chunk);
        }
        kbuf += chunk;
        uaddr += chunk;
        n -= chunk;
    }
    return PEACHOS_ALL_OK;
}

int copy_from_user(struct task* task, void* kdst, const void* usrc, size_t n)
{
    return user_copy(task, kdst, (uint32_t)usrc, n, false);
}

int copy_to_user(struct task* task, void* udst, const void* ksrc, size_t n)
{
    return user_copy(task, (uint8_t*)ksrc, (uint32_t)udst, n, true);
}

int strncpy_from_user(struct task* task, char* kdst, const void* usrc, size_t max)
{
    uint32_t uaddr = (uint32_t)usrc;
    size_t i = 0;
    while (i < max)
    {
        /* Uma tradução por página; depois copia até o fim dela. */
        uint8_t* phys;
        int res = user_translate(task, uaddr + (uint32_t)i, false, &phys);
        if (res < 0)
        {
            return res;
        }

        size_t in_page = PAGING_PAGE_SIZE - ((uaddr + i) % PAGING_PAGE_SIZE);
        for (size_t j = 0; j < in_page && i < max; j++, i++)
        {
            kdst[i] = (char)phys[j];
            if (kdst[i] == '\0')
            {
                return (int)i;
            }
        }
    }

    if (max > 0)
    {
        kdst[max - 1] = '\0';
    }
    return -ENAMETOOLONG;
}

int task_get_syscall_arg(struct task* task, int index, uint32_t* out)
{
    return copy_from_user(task, out, (const void*)(task->registers.esp + 4u * (uint32_t)index), sizeof(*out));
}

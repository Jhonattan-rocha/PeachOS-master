#include "loader/formats/elfloader.h"
#include "fs/file.h"
#include "status.h"
#include "kernel.h"
#include "memory/heap/kheap.h"
#include "memory/paging/paging.h"
#include "lib/string.h"
#include <stdbool.h>

/* Faixa onde os segmentos de um programa podem morar: do endereço base até
 * o início do heap do kernel (que é mapeado em identidade). */
#define USER_SEGMENT_MIN PEACHOS_PROGRAM_VIRTUAL_ADDRESS
#define USER_SEGMENT_MAX PEACHOS_HEAP_ADDRESS

static const uint8_t elf_signature[] = { 0x7F, 'E', 'L', 'F' };

/* a + b <= limit, sem estourar 32 bits */
static bool fits(uint32_t a, uint32_t b, uint32_t limit)
{
    return a <= limit && b <= limit - a;
}

int elf_validate(const void* data, uint32_t size)
{
    const struct elf_header* h = data;

    if (size < sizeof(struct elf_header) ||
        memcmp(h->e_ident, elf_signature, sizeof(elf_signature)) != 0 ||
        h->e_ident[EI_CLASS] != ELFCLASS32 ||
        h->e_ident[EI_DATA] != ELFDATA2LSB ||
        h->e_type != ET_EXEC ||
        h->e_machine != EM_386 ||
        h->e_phoff == 0 || h->e_phnum == 0 ||
        h->e_phentsize != sizeof(struct elf32_phdr) ||
        !fits(h->e_phoff, (uint32_t)h->e_phnum * sizeof(struct elf32_phdr), size))
    {
        return -EINFORMAT;
    }

    const struct elf32_phdr* phdrs = (const struct elf32_phdr*)((const uint8_t*)data + h->e_phoff);
    int loads = 0;
    bool entry_ok = false;

    for (int i = 0; i < h->e_phnum; i++)
    {
        const struct elf32_phdr* p = &phdrs[i];
        if (p->p_type != PT_LOAD)
        {
            continue;
        }
        if (++loads > PEACHOS_MAX_PROGRAM_SEGMENTS ||
            p->p_filesz > p->p_memsz ||
            !fits(p->p_offset, p->p_filesz, size) ||
            p->p_vaddr < USER_SEGMENT_MIN ||
            !fits(p->p_vaddr, p->p_memsz, USER_SEGMENT_MAX))
        {
            return -EINFORMAT;
        }

        /* Dois segmentos na mesma página: o segundo mapeamento apagaria o
         * primeiro. Nosso linker script alinha tudo em 4 KiB. */
        uint32_t start = p->p_vaddr & ~(PAGING_PAGE_SIZE - 1);
        uint32_t end = ALIGN_UP(p->p_vaddr + p->p_memsz, PAGING_PAGE_SIZE);
        for (int j = 0; j < i; j++)
        {
            const struct elf32_phdr* q = &phdrs[j];
            if (q->p_type != PT_LOAD)
            {
                continue;
            }
            uint32_t qs = q->p_vaddr & ~(PAGING_PAGE_SIZE - 1);
            uint32_t qe = ALIGN_UP(q->p_vaddr + q->p_memsz, PAGING_PAGE_SIZE);
            if (start < qe && qs < end)
            {
                return -EINFORMAT;
            }
        }

        if (h->e_entry >= p->p_vaddr && h->e_entry < p->p_vaddr + p->p_memsz)
        {
            entry_ok = true;
        }
    }

    return (loads > 0 && entry_ok) ? PEACHOS_ALL_OK : -EINFORMAT;
}

static int read_whole_file(const char* filename, uint8_t** data_out, uint32_t* size_out)
{
    int fd = vfs_open(filename, "r");
    if (fd < 0)
    {
        return fd;
    }

    struct peachos_stat stat;
    int res = vfs_stat(fd, &stat);
    if (res == PEACHOS_ALL_OK && (stat.flags & PEACHOS_STAT_DIRECTORY))
    {
        res = -EISDIR;
    }
    if (res == PEACHOS_ALL_OK && stat.size == 0)
    {
        res = -EINFORMAT;
    }

    uint8_t* data = NULL;
    if (res == PEACHOS_ALL_OK)
    {
        data = kmalloc(stat.size);
        res = data ? vfs_read(fd, data, stat.size) : -ENOMEM;
        if (res >= 0)
        {
            res = (uint32_t)res == stat.size ? PEACHOS_ALL_OK : -EIO;
        }
    }

    vfs_close(fd);
    if (res < 0)
    {
        kfree(data);
        return res;
    }
    *data_out = data;
    *size_out = stat.size;
    return PEACHOS_ALL_OK;
}

void elf_close(struct elf_file* file)
{
    if (!file)
    {
        return;
    }
    for (int i = 0; i < file->segment_count; i++)
    {
        kfree(file->segments[i].phys);
    }
    kfree(file);
}

/*
 * Cada segmento PT_LOAD ganha memória própria, do tamanho de p_memsz
 * arredondado para páginas, com o .bss já zerado (kzalloc). O original
 * mapeava direto sobre o arquivo carregado: o .bss enxergava o que vinha
 * depois no arquivo (tabelas de símbolos etc.) em vez de zeros (P06).
 * Depois de copiados os segmentos, o arquivo em si é liberado.
 */
int elf_load(const char* filename, struct elf_file** file_out)
{
    uint8_t* data;
    uint32_t size;
    int res = read_whole_file(filename, &data, &size);
    if (res < 0)
    {
        return res;
    }

    res = elf_validate(data, size);
    struct elf_file* file = NULL;
    if (res == PEACHOS_ALL_OK)
    {
        file = kzalloc(sizeof(struct elf_file));
        res = file ? PEACHOS_ALL_OK : -ENOMEM;
    }

    if (res == PEACHOS_ALL_OK)
    {
        const struct elf_header* h = (const struct elf_header*)data;
        const struct elf32_phdr* phdrs = (const struct elf32_phdr*)(data + h->e_phoff);
        strlcpy(file->filename, filename, sizeof(file->filename));
        file->entry = h->e_entry;

        for (int i = 0; i < h->e_phnum && res == PEACHOS_ALL_OK; i++)
        {
            const struct elf32_phdr* p = &phdrs[i];
            if (p->p_type != PT_LOAD || p->p_memsz == 0)
            {
                continue;
            }

            uint32_t page_start = p->p_vaddr & ~(PAGING_PAGE_SIZE - 1);
            uint32_t bytes = ALIGN_UP(p->p_vaddr + p->p_memsz, PAGING_PAGE_SIZE) - page_start;
            uint8_t* mem = kzalloc(bytes);
            if (!mem)
            {
                res = -ENOMEM;
                break;
            }
            memcpy(mem + (p->p_vaddr - page_start), data + p->p_offset, p->p_filesz);

            struct elf_segment* seg = &file->segments[file->segment_count++];
            seg->phys = mem;
            seg->vaddr = page_start;
            seg->size = bytes;
            seg->flags = p->p_flags;
        }
    }

    kfree(data);
    if (res < 0)
    {
        elf_close(file);
        return res;
    }
    *file_out = file;
    return PEACHOS_ALL_OK;
}

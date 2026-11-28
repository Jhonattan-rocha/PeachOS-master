#include "memory/paging/paging.h"
#include "memory/heap/kheap.h"
#include "status.h"
#include "lib/string.h"

/* paging.asm */
void paging_load_directory(uint32_t* directory);

#define PAGE_FRAME_MASK 0xFFFFF000
#define DIRECTORY_FLAGS (PAGING_IS_PRESENT | PAGING_IS_WRITEABLE | PAGING_ACCESS_FROM_ALL)

static uint32_t* current_directory = NULL;

static inline uint32_t table_index_of(void* virt)
{
    return (uint32_t)virt >> 22;
}

static inline uint32_t entry_index_of(void* virt)
{
    return ((uint32_t)virt >> 12) & 0x3FF;
}

static inline bool table_is_private(struct paging_4gb_chunk* chunk, uint32_t ti)
{
    return chunk->private_tables[ti / 32] & (1u << (ti % 32));
}

static inline void mark_table_private(struct paging_4gb_chunk* chunk, uint32_t ti)
{
    chunk->private_tables[ti / 32] |= 1u << (ti % 32);
}

static inline void invlpg(void* addr)
{
    __asm__ volatile("invlpg (%0)" : : "r"(addr) : "memory");
}

struct paging_4gb_chunk* paging_new_4gb(uint8_t flags)
{
    struct paging_4gb_chunk* chunk = kzalloc(sizeof(struct paging_4gb_chunk));
    uint32_t* directory = kzalloc(sizeof(uint32_t) * PAGING_TOTAL_ENTRIES_PER_TABLE);
    if (!chunk || !directory)
    {
        kfree(chunk);
        kfree(directory);
        return NULL;
    }
    chunk->directory_entry = directory;

    uint32_t offset = 0;
    for (uint32_t i = 0; i < PAGING_TOTAL_ENTRIES_PER_TABLE; i++)
    {
        uint32_t* table = kmalloc(sizeof(uint32_t) * PAGING_TOTAL_ENTRIES_PER_TABLE);
        if (!table)
        {
            paging_free_4gb(chunk);
            return NULL;
        }
        for (uint32_t b = 0; b < PAGING_TOTAL_ENTRIES_PER_TABLE; b++)
        {
            table[b] = (offset + b * PAGING_PAGE_SIZE) | flags;
        }
        offset += PAGING_TOTAL_ENTRIES_PER_TABLE * PAGING_PAGE_SIZE;
        directory[i] = (uint32_t)table | DIRECTORY_FLAGS;
        mark_table_private(chunk, i);
    }

    return chunk;
}

struct paging_4gb_chunk* paging_new_shared(struct paging_4gb_chunk* kernel)
{
    struct paging_4gb_chunk* chunk = kzalloc(sizeof(struct paging_4gb_chunk));
    uint32_t* directory = kmalloc(sizeof(uint32_t) * PAGING_TOTAL_ENTRIES_PER_TABLE);
    if (!chunk || !directory)
    {
        kfree(chunk);
        kfree(directory);
        return NULL;
    }

    memcpy(directory, kernel->directory_entry, sizeof(uint32_t) * PAGING_TOTAL_ENTRIES_PER_TABLE);
    chunk->directory_entry = directory;
    return chunk;
}

void paging_switch(struct paging_4gb_chunk* directory)
{
    paging_load_directory(directory->directory_entry);
    current_directory = directory->directory_entry;
}

void paging_free_4gb(struct paging_4gb_chunk* chunk)
{
    if (!chunk)
    {
        return;
    }

    for (uint32_t i = 0; i < PAGING_TOTAL_ENTRIES_PER_TABLE; i++)
    {
        if (table_is_private(chunk, i))
        {
            kfree((void*)(chunk->directory_entry[i] & PAGE_FRAME_MASK));
        }
    }

    kfree(chunk->directory_entry);
    kfree(chunk);
}

uint32_t* paging_4gb_chunk_get_directory(struct paging_4gb_chunk* chunk)
{
    return chunk->directory_entry;
}

bool paging_is_aligned(void* addr)
{
    return ((uint32_t)addr % PAGING_PAGE_SIZE) == 0;
}

void* paging_align_address(void* ptr)
{
    uint32_t addr = (uint32_t)ptr;
    if (addr % PAGING_PAGE_SIZE)
    {
        addr += PAGING_PAGE_SIZE - (addr % PAGING_PAGE_SIZE);
    }
    return (void*)addr;
}

void* paging_align_to_lower_page(void* addr)
{
    uint32_t a = (uint32_t)addr;
    return (void*)(a - (a % PAGING_PAGE_SIZE));
}

int paging_set(struct paging_4gb_chunk* chunk, void* virt, uint32_t val)
{
    if (!paging_is_aligned(virt))
    {
        return -EINVARG;
    }

    uint32_t ti = table_index_of(virt);
    uint32_t* directory = chunk->directory_entry;

    if (!table_is_private(chunk, ti))
    {
        /* A tabela ainda é a do kernel: copia antes de alterar. */
        uint32_t* shared = (uint32_t*)(directory[ti] & PAGE_FRAME_MASK);
        uint32_t* copy = kmalloc(PAGING_PAGE_SIZE);
        if (!copy)
        {
            return -ENOMEM;
        }
        memcpy(copy, shared, PAGING_PAGE_SIZE);
        directory[ti] = (uint32_t)copy | DIRECTORY_FLAGS;
        mark_table_private(chunk, ti);
    }

    uint32_t* table = (uint32_t*)(directory[ti] & PAGE_FRAME_MASK);
    table[entry_index_of(virt)] = val;

    /* Se o diretório está ativo, a TLB pode ter a tradução antiga em cache. */
    if (directory == current_directory)
    {
        invlpg(virt);
    }
    return PEACHOS_ALL_OK;
}

int paging_map(struct paging_4gb_chunk* directory, void* virt, void* phys, int flags)
{
    if (((uint32_t)virt % PAGING_PAGE_SIZE) || ((uint32_t)phys % PAGING_PAGE_SIZE))
    {
        return -EINVARG;
    }
    return paging_set(directory, virt, (uint32_t)phys | (uint32_t)flags);
}

int paging_map_range(struct paging_4gb_chunk* directory, void* virt, void* phys, int count, int flags)
{
    for (int i = 0; i < count; i++)
    {
        int res = paging_map(directory, virt, phys, flags);
        if (res < 0)
        {
            return res;
        }
        virt = (uint8_t*)virt + PAGING_PAGE_SIZE;
        phys = (uint8_t*)phys + PAGING_PAGE_SIZE;
    }
    return PEACHOS_ALL_OK;
}

int paging_map_to(struct paging_4gb_chunk* directory, void* virt, void* phys, void* phys_end, int flags)
{
    if (!paging_is_aligned(virt) || !paging_is_aligned(phys) || !paging_is_aligned(phys_end))
    {
        return -EINVARG;
    }
    if ((uint32_t)phys_end < (uint32_t)phys)
    {
        return -EINVARG;
    }

    uint32_t total_bytes = (uint32_t)phys_end - (uint32_t)phys;
    return paging_map_range(directory, virt, phys, (int)(total_bytes / PAGING_PAGE_SIZE), flags);
}

uint32_t paging_get(uint32_t* directory, void* virt)
{
    uint32_t entry = directory[table_index_of(virt)];
    if (!(entry & PAGING_IS_PRESENT))
    {
        return 0;
    }
    uint32_t* table = (uint32_t*)(entry & PAGE_FRAME_MASK);
    return table[entry_index_of(virt)];
}

void* paging_get_physical_address(uint32_t* directory, void* virt)
{
    uint32_t entry = paging_get(directory, paging_align_to_lower_page(virt));
    return (void*)((entry & PAGE_FRAME_MASK) + ((uint32_t)virt % PAGING_PAGE_SIZE));
}

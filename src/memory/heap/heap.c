#include "memory/heap/heap.h"
#include "status.h"
#include "lib/string.h"
#include <stdbool.h>

static int heap_validate_table(void* ptr, void* end, struct heap_table* table)
{
    size_t table_size = (size_t)((uint8_t*)end - (uint8_t*)ptr);
    size_t total_blocks = table_size / PEACHOS_HEAP_BLOCK_SIZE;
    return table->total == total_blocks ? PEACHOS_ALL_OK : -EINVARG;
}

static bool heap_validate_alignment(void* ptr)
{
    return ((uintptr_t)ptr % PEACHOS_HEAP_BLOCK_SIZE) == 0;
}

int heap_create(struct heap* heap, void* ptr, void* end, struct heap_table* table)
{
    if (!heap_validate_alignment(ptr) || !heap_validate_alignment(end))
    {
        return -EINVARG;
    }

    memset(heap, 0, sizeof(struct heap));
    heap->saddr = ptr;
    heap->table = table;

    int res = heap_validate_table(ptr, end, table);
    if (res < 0)
    {
        return res;
    }

    memset(table->entries, HEAP_BLOCK_TABLE_ENTRY_FREE, sizeof(HEAP_BLOCK_TABLE_ENTRY) * table->total);
    return PEACHOS_ALL_OK;
}

static inline bool entry_is_free(HEAP_BLOCK_TABLE_ENTRY entry)
{
    return (entry & 0x0F) == HEAP_BLOCK_TABLE_ENTRY_FREE;
}

/*
 * Procura `total_blocks` blocos livres consecutivos (first fit).
 * O original devolvia o início de uma sequência livre mesmo quando ela era
 * menor que o pedido, se chegasse ao fim da tabela (bug M02).
 */
static int heap_get_start_block(struct heap* heap, size_t total_blocks)
{
    struct heap_table* table = heap->table;
    size_t run = 0;

    for (size_t i = 0; i < table->total; i++)
    {
        if (!entry_is_free(table->entries[i]))
        {
            run = 0;
            continue;
        }

        if (++run == total_blocks)
        {
            return (int)(i + 1 - total_blocks);
        }
    }

    return -ENOMEM;
}

static void* heap_block_to_address(struct heap* heap, size_t block)
{
    return (uint8_t*)heap->saddr + block * PEACHOS_HEAP_BLOCK_SIZE;
}

static void heap_mark_blocks_taken(struct heap* heap, size_t start_block, size_t total_blocks)
{
    size_t end_block = start_block + total_blocks - 1;

    for (size_t i = start_block; i <= end_block; i++)
    {
        HEAP_BLOCK_TABLE_ENTRY entry = HEAP_BLOCK_TABLE_ENTRY_TAKEN;
        if (i == start_block)
        {
            entry |= HEAP_BLOCK_IS_FIRST;
        }
        if (i != end_block)
        {
            entry |= HEAP_BLOCK_HAS_NEXT;
        }
        heap->table->entries[i] = entry;
    }
    heap->used_blocks += total_blocks;
}

void* heap_malloc(struct heap* heap, size_t size)
{
    /* malloc(0) devolvia um endereço sem marcar nenhum bloco, e a próxima
     * alocação recebia o mesmo endereço (bug M03). */
    if (size == 0 || size > heap->table->total * PEACHOS_HEAP_BLOCK_SIZE)
    {
        return NULL;
    }

    size_t total_blocks = (size + PEACHOS_HEAP_BLOCK_SIZE - 1) / PEACHOS_HEAP_BLOCK_SIZE;
    int start_block = heap_get_start_block(heap, total_blocks);
    if (start_block < 0)
    {
        return NULL;
    }

    heap_mark_blocks_taken(heap, (size_t)start_block, total_blocks);
    return heap_block_to_address(heap, (size_t)start_block);
}

/* Converte e valida um ponteiro: devolve o bloco ou -enum heap_free_error. */
static int heap_pointer_to_block(struct heap* heap, void* ptr)
{
    uintptr_t start = (uintptr_t)heap->saddr;
    uintptr_t end = start + heap->table->total * PEACHOS_HEAP_BLOCK_SIZE;
    uintptr_t addr = (uintptr_t)ptr;

    if (addr < start || addr >= end)
    {
        return -HEAP_FREE_OUT_OF_RANGE;
    }
    if ((addr - start) % PEACHOS_HEAP_BLOCK_SIZE)
    {
        return -HEAP_FREE_MISALIGNED;
    }

    size_t block = (addr - start) / PEACHOS_HEAP_BLOCK_SIZE;
    HEAP_BLOCK_TABLE_ENTRY entry = heap->table->entries[block];
    if (entry_is_free(entry))
    {
        return -HEAP_FREE_NOT_ALLOCATED;
    }
    if (!(entry & HEAP_BLOCK_IS_FIRST))
    {
        return -HEAP_FREE_NOT_FIRST;
    }
    return (int)block;
}

/*
 * O original calculava o bloco por divisão e liberava sem conferir nada:
 * kfree(NULL) escrevia ANTES da tabela, e um ponteiro do meio de uma struct
 * liberava a alocação inteira — que é exatamente o bug do mkdir (M01/F01).
 */
int heap_free(struct heap* heap, void* ptr)
{
    if (!ptr)
    {
        return HEAP_FREE_OK;
    }

    int block = heap_pointer_to_block(heap, ptr);
    if (block < 0)
    {
        return block;
    }

    struct heap_table* table = heap->table;
    for (size_t i = (size_t)block; i < table->total; i++)
    {
        HEAP_BLOCK_TABLE_ENTRY entry = table->entries[i];
        table->entries[i] = HEAP_BLOCK_TABLE_ENTRY_FREE;
        heap->used_blocks--;
        if (!(entry & HEAP_BLOCK_HAS_NEXT))
        {
            break;
        }
    }
    return HEAP_FREE_OK;
}

size_t heap_allocation_size(struct heap* heap, void* ptr)
{
    int block = heap_pointer_to_block(heap, ptr);
    if (block < 0)
    {
        return 0;
    }

    size_t blocks = 0;
    for (size_t i = (size_t)block; i < heap->table->total; i++)
    {
        blocks++;
        if (!(heap->table->entries[i] & HEAP_BLOCK_HAS_NEXT))
        {
            break;
        }
    }
    return blocks * PEACHOS_HEAP_BLOCK_SIZE;
}

#include "memory/heap/kheap.h"
#include "memory/heap/heap.h"
#include "config.h"
#include "kernel.h"
#include "lib/string.h"

static struct heap kernel_heap;
static struct heap_table kernel_heap_table;

void kheap_init(void)
{
    kernel_heap_table.entries = (HEAP_BLOCK_TABLE_ENTRY*)(PEACHOS_HEAP_TABLE_ADDRESS);
    kernel_heap_table.total = PEACHOS_HEAP_SIZE_BYTES / PEACHOS_HEAP_BLOCK_SIZE;

    void* end = (void*)(PEACHOS_HEAP_ADDRESS + PEACHOS_HEAP_SIZE_BYTES);
    if (heap_create(&kernel_heap, (void*)PEACHOS_HEAP_ADDRESS, end, &kernel_heap_table) < 0)
    {
        panic("falha ao criar o heap do kernel");
    }
}

void* kmalloc(size_t size)
{
    return heap_malloc(&kernel_heap, size);
}

void* kzalloc(size_t size)
{
    void* ptr = kmalloc(size);
    if (ptr)
    {
        memset(ptr, 0x00, size);
    }
    return ptr;
}

void kfree(void* ptr)
{
    static const char* const reasons[] = {
        [HEAP_FREE_OUT_OF_RANGE] = "fora do heap",
        [HEAP_FREE_MISALIGNED] = "nao aponta para o inicio de um bloco",
        [HEAP_FREE_NOT_ALLOCATED] = "bloco ja livre (double free?)",
        [HEAP_FREE_NOT_FIRST] = "aponta para o meio de uma alocacao",
    };

    int res = heap_free(&kernel_heap, ptr);
    if (res < 0)
    {
        /* Falhar alto e cedo: a alternativa é corrupção silenciosa. */
        panic("kfree(%p): ponteiro invalido, %s", ptr, reasons[-res]);
    }
}

size_t kheap_used_bytes(void)
{
    return kernel_heap.used_blocks * PEACHOS_HEAP_BLOCK_SIZE;
}

size_t kheap_total_bytes(void)
{
    return kernel_heap_table.total * PEACHOS_HEAP_BLOCK_SIZE;
}

size_t kheap_allocation_size(void* ptr)
{
    return heap_allocation_size(&kernel_heap, ptr);
}

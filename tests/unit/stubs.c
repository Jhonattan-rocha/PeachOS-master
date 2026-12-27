/*
 * Substitutos do que só existe no kernel de verdade.
 *
 * O heap usa o MESMO alocador do kernel (heap.c), sobre uma área estática.
 * Para o AddressSanitizer enxergar os erros, cada alocação tem o fim do
 * último bloco "envenenado" e os blocos liberados também: um acesso além do
 * pedido ou depois do kfree vira um relatório do ASan com a linha exata.
 */

#include "tests/unit/stubs.h"
#include "memory/heap/heap.h"
#include "memory/heap/kheap.h"
#include "drivers/rtc.h"
#include "kernel.h"
#include "lib/string.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
#else
#define ASAN_POISON_MEMORY_REGION(a, s) ((void)(a), (void)(s))
#define ASAN_UNPOISON_MEMORY_REGION(a, s) ((void)(a), (void)(s))
#endif

#define ARENA_BLOCKS 8192   /* 32 MiB */

static unsigned char arena[ARENA_BLOCKS * PEACHOS_HEAP_BLOCK_SIZE] __attribute__((aligned(4096)));
static HEAP_BLOCK_TABLE_ENTRY table_entries[ARENA_BLOCKS];
static struct heap_table table = { .entries = table_entries, .total = ARENA_BLOCKS };
static struct heap heap;
static int heap_ready = 0;

void test_heap_reset(void)
{
    ASAN_UNPOISON_MEMORY_REGION(arena, sizeof(arena));
    if (heap_create(&heap, arena, arena + sizeof(arena), &table) < 0)
    {
        abort();
    }
    ASAN_POISON_MEMORY_REGION(arena, sizeof(arena));
    heap_ready = 1;
}

size_t test_heap_used_blocks(void)
{
    return heap.used_blocks;
}

void* kmalloc(size_t size)
{
    if (!heap_ready)
    {
        test_heap_reset();
    }
    void* ptr = heap_malloc(&heap, size);
    if (ptr)
    {
        ASAN_UNPOISON_MEMORY_REGION(ptr, size);
    }
    return ptr;
}

void* kzalloc(size_t size)
{
    void* ptr = kmalloc(size);
    if (ptr)
    {
        memset(ptr, 0, size);
    }
    return ptr;
}

void kfree(void* ptr)
{
    size_t size = ptr ? heap_allocation_size(&heap, ptr) : 0;
    int res = heap_free(&heap, ptr);
    if (res < 0)
    {
        panic("kfree(%p): ponteiro invalido (%d)", ptr, res);
    }
    if (size)
    {
        ASAN_POISON_MEMORY_REGION(ptr, size);
    }
}

size_t kheap_allocation_size(void* ptr)
{
    return heap_allocation_size(&heap, ptr);
}

char stub_kprintf_last[512];

int kprintf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(stub_kprintf_last, sizeof(stub_kprintf_last), fmt, ap);
    va_end(ap);
    return n;
}

void panic(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "PANIC: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    abort();
}

void rtc_read(struct rtc_time* out)
{
    *out = (struct rtc_time){ .year = 2026, .month = 11, .day = 27,
                              .hour = 20, .minute = 30, .second = 42 };
}

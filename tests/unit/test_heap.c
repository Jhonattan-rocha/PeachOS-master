/* Testes do alocador de blocos (src/memory/heap/heap.c). */

#include "tests/unit/test.h"
#include "memory/heap/heap.h"
#include <stdlib.h>

#define BLOCKS 16
#define BS PEACHOS_HEAP_BLOCK_SIZE

static unsigned char area[BLOCKS * BS] __attribute__((aligned(4096)));
static HEAP_BLOCK_TABLE_ENTRY entries[BLOCKS];
static struct heap_table table = { .entries = entries, .total = BLOCKS };
static struct heap heap;

static void fresh(void)
{
    if (heap_create(&heap, area, area + sizeof(area), &table) != 0)
    {
        abort();
    }
}

TEST(create_rejects_misaligned)
{
    CHECK(heap_create(&heap, area + 1, area + sizeof(area), &table) < 0);
    struct heap_table wrong = { .entries = entries, .total = BLOCKS - 1 };
    CHECK(heap_create(&heap, area, area + sizeof(area), &wrong) < 0);
}

TEST(malloc_rounds_to_blocks)
{
    fresh();
    unsigned char* a = heap_malloc(&heap, 1);
    unsigned char* b = heap_malloc(&heap, BS + 1);
    unsigned char* c = heap_malloc(&heap, BS);
    CHECK(a == area);
    CHECK(b == area + BS);
    CHECK(c == area + 3 * BS);
    CHECK_EQ(heap.used_blocks, 4);
    CHECK_EQ(heap_allocation_size(&heap, b), 2 * BS);
}

/* M03: malloc(0) devolvia um endereço sem marcar blocos. */
TEST(malloc_zero_returns_null)
{
    fresh();
    CHECK(heap_malloc(&heap, 0) == NULL);
    void* a = heap_malloc(&heap, 10);
    void* b = heap_malloc(&heap, 10);
    CHECK(a != b);
}

/* M02: uma sequência livre no fim, menor que o pedido, era aceita. */
TEST(no_partial_run_at_end)
{
    fresh();
    void* blocks[BLOCKS];
    for (int i = 0; i < BLOCKS; i++)
    {
        blocks[i] = heap_malloc(&heap, 1);
        CHECK(blocks[i] != NULL);
    }
    CHECK(heap_malloc(&heap, 1) == NULL);

    heap_free(&heap, blocks[BLOCKS - 1]);
    heap_free(&heap, blocks[BLOCKS - 2]);
    CHECK(heap_malloc(&heap, 3 * BS) == NULL);    /* só há 2 livres no fim */
    CHECK(heap_malloc(&heap, 2 * BS) == blocks[BLOCKS - 2]);
}

TEST(free_reuses_first_fit)
{
    fresh();
    void* a = heap_malloc(&heap, 2 * BS);
    void* b = heap_malloc(&heap, BS);
    CHECK_EQ(heap_free(&heap, a), HEAP_FREE_OK);
    CHECK(heap_malloc(&heap, BS) == a);
    CHECK(heap_malloc(&heap, BS) == (unsigned char*)a + BS);
    CHECK(heap_malloc(&heap, BS) == (unsigned char*)b + BS);
}

/* M01: kfree aceitava qualquer ponteiro — a raiz do bug do mkdir (F01). */
TEST(free_validates_pointer)
{
    fresh();
    unsigned char* a = heap_malloc(&heap, 2 * BS);

    CHECK_EQ(heap_free(&heap, NULL), HEAP_FREE_OK);
    CHECK_EQ(heap_free(&heap, area - BS), -HEAP_FREE_OUT_OF_RANGE);
    CHECK_EQ(heap_free(&heap, area + sizeof(area)), -HEAP_FREE_OUT_OF_RANGE);
    CHECK_EQ(heap_free(&heap, a + 0x40), -HEAP_FREE_MISALIGNED);   /* &fat_private->root_directory */
    CHECK_EQ(heap_free(&heap, a + BS), -HEAP_FREE_NOT_FIRST);
    CHECK_EQ(heap.used_blocks, 2);   /* nada foi liberado pelas tentativas inválidas */

    CHECK_EQ(heap_free(&heap, a), HEAP_FREE_OK);
    CHECK_EQ(heap_free(&heap, a), -HEAP_FREE_NOT_ALLOCATED);      /* double free */
    CHECK_EQ(heap.used_blocks, 0);
}

TEST(multi_block_free_releases_all)
{
    fresh();
    void* a = heap_malloc(&heap, 5 * BS);
    void* b = heap_malloc(&heap, BS);
    heap_free(&heap, a);
    CHECK_EQ(heap.used_blocks, 1);
    CHECK(heap_malloc(&heap, 5 * BS) == a);
    CHECK_EQ(heap_allocation_size(&heap, b), BS);
}

int main(void)
{
    RUN(create_rejects_misaligned);
    RUN(malloc_rounds_to_blocks);
    RUN(malloc_zero_returns_null);
    RUN(no_partial_run_at_end);
    RUN(free_reuses_first_fit);
    RUN(free_validates_pointer);
    RUN(multi_block_free_releases_all);
    return test_summary("heap");
}

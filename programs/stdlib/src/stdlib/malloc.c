/*
 * malloc da libpeach
 *
 * O heap do processo é uma região contínua obtida com sbrk(), dividida em
 * BLOCOS consecutivos, cada um com um cabeçalho de 16 bytes:
 *
 *   heap_start                                                   heap_end
 *   ┌────────┬─────────┬────────┬───────────────┬────────┬────────────┐
 *   │cab|dado│cab|dado │cab|    │ cab|  livre   │cab|dado│ cab| livre │
 *   └────────┴─────────┴────────┴───────────────┴────────┴────────────┘
 *     usado    usado     usado       livre        usado      livre
 *
 * Os blocos LIVRES formam uma lista encadeada ordenada por endereço. Com a
 * lista ordenada, ao liberar um bloco é fácil juntá-lo com os vizinhos
 * livres; assim o heap não se fragmenta em pedacinhos inúteis.
 *
 *   malloc: primeiro bloco livre que caiba (first fit); se sobrar bastante,
 *           divide em dois. Se nenhum couber, pede mais memória com sbrk.
 *   free:   confere o cabeçalho (detecta free inválido e duplo), devolve à
 *           lista e junta com os vizinhos.
 */

#include "stdlib/stdlib.h"
#include "peachos.h"
#include "lib/string.h"
#include "lib/printf.h"
#include <stdint.h>

#define ALIGNMENT   16
#define GROW_MIN    (64 * 1024)
#define MAGIC_USED  0x55534544u   /* "USED" */
#define MAGIC_FREE  0x46524545u   /* "FREE" */

struct block
{
    size_t size;            /* bytes do bloco inteiro, com o cabeçalho (múltiplo de 16) */
    uint32_t magic;         /* MAGIC_USED ou MAGIC_FREE                                  */
    struct block* next;     /* próximo livre (só vale enquanto o bloco está livre)       */
    uint32_t reserved;
};

_Static_assert(sizeof(struct block) == ALIGNMENT, "o cabeçalho mantém os dados alinhados em 16");

#define HEADER    sizeof(struct block)
#define MIN_SPLIT (HEADER + ALIGNMENT)   /* sobra mínima para valer a pena dividir */

static struct block* free_list = NULL;
static uint8_t* heap_start = NULL;
static uint8_t* heap_end = NULL;

static size_t align_up(size_t value)
{
    return (value + ALIGNMENT - 1) & ~(size_t)(ALIGNMENT - 1);
}

static void heap_corrupted(const char* what, const void* ptr) __attribute__((noreturn));
static void heap_corrupted(const char* what, const void* ptr)
{
    char msg[96];
    snprintf(msg, sizeof(msg), "\nmalloc: heap corrompido: %s (%p)\n", what, ptr);
    print(msg);
    exit(134);
}

static struct block* block_of(void* ptr)
{
    return (struct block*)((uint8_t*)ptr - HEADER);
}

static struct block* block_after(struct block* b)
{
    return (struct block*)((uint8_t*)b + b->size);
}

/* Põe `b` na lista livre (ordenada) e junta com os vizinhos encostados. */
static void insert_free(struct block* b)
{
    b->magic = MAGIC_FREE;

    struct block* prev = NULL;
    struct block* cur = free_list;
    while (cur && cur < b)
    {
        prev = cur;
        cur = cur->next;
    }

    b->next = cur;
    if (prev)
    {
        prev->next = b;
    }
    else
    {
        free_list = b;
    }

    if (cur && block_after(b) == cur)          /* junta com o seguinte */
    {
        b->size += cur->size;
        b->next = cur->next;
        cur->magic = 0;
    }
    if (prev && block_after(prev) == b)        /* junta com o anterior */
    {
        prev->size += b->size;
        prev->next = b->next;
        b->magic = 0;
    }
}

static void remove_free(struct block* b)
{
    struct block** link = &free_list;
    while (*link && *link != b)
    {
        link = &(*link)->next;
    }
    if (*link)
    {
        *link = b->next;
    }
}

/* Pede pelo menos `need` bytes ao kernel e os acrescenta como bloco livre. */
static int grow(size_t need)
{
    size_t size = need > GROW_MIN ? need : GROW_MIN;
    size = (size + 4095) & ~(size_t)4095;
    if (size > (size_t)INT32_MAX)
    {
        return 0;
    }

    void* old = sbrk((int)size);
    if (old == (void*)-1)
    {
        return 0;
    }
    if (!heap_start)
    {
        heap_start = old;
    }
    if (old != heap_end && heap_end)
    {
        heap_corrupted("sbrk devolveu memoria nao contigua", old);
    }
    heap_end = (uint8_t*)old + size;

    struct block* b = old;
    b->size = size;
    insert_free(b);
    return 1;
}

/* Corta `b` em `need` bytes e devolve o resto à lista livre, se valer a pena. */
static void split(struct block* b, size_t need)
{
    if (b->size - need >= MIN_SPLIT)
    {
        struct block* rest = (struct block*)((uint8_t*)b + need);
        rest->size = b->size - need;
        b->size = need;
        insert_free(rest);
    }
}

void* malloc(size_t size)
{
    if (size == 0 || size > (size_t)INT32_MAX - 2 * HEADER)
    {
        return NULL;
    }
    size_t need = align_up(size + HEADER);

    for (;;)
    {
        for (struct block* b = free_list; b; b = b->next)
        {
            if (b->magic != MAGIC_FREE)
            {
                heap_corrupted("lista livre sobrescrita", b);
            }
            if (b->size >= need)
            {
                remove_free(b);
                b->magic = MAGIC_USED;
                b->next = NULL;
                split(b, need);
                return (uint8_t*)b + HEADER;
            }
        }
        if (!grow(need))
        {
            return NULL;
        }
    }
}

static struct block* checked_block(void* ptr)
{
    if ((uintptr_t)ptr % ALIGNMENT || (uint8_t*)ptr < heap_start + HEADER || (uint8_t*)ptr >= heap_end)
    {
        heap_corrupted("free/realloc de ponteiro que nao veio do malloc", ptr);
    }
    struct block* b = block_of(ptr);
    if (b->magic == MAGIC_FREE)
    {
        heap_corrupted("free duplo", ptr);
    }
    if (b->magic != MAGIC_USED)
    {
        heap_corrupted("cabecalho do bloco sobrescrito", ptr);
    }
    return b;
}

void free(void* ptr)
{
    if (!ptr)
    {
        return;
    }
    insert_free(checked_block(ptr));
}

void* realloc(void* ptr, size_t size)
{
    if (!ptr)
    {
        return malloc(size);
    }
    if (size == 0)
    {
        free(ptr);
        return NULL;
    }
    if (size > (size_t)INT32_MAX - 2 * HEADER)
    {
        return NULL;
    }

    struct block* b = checked_block(ptr);
    size_t need = align_up(size + HEADER);

    /* Encolher, ou crescer engolindo o vizinho livre: sem copiar nada. */
    struct block* next = block_after(b);
    if (b->size < need && (uint8_t*)next < heap_end && next->magic == MAGIC_FREE &&
        b->size + next->size >= need)
    {
        remove_free(next);
        next->magic = 0;
        b->size += next->size;
    }
    if (b->size >= need)
    {
        split(b, need);
        return ptr;
    }

    void* fresh = malloc(size);
    if (!fresh)
    {
        return NULL;   /* o bloco original continua válido, como manda o C */
    }
    memcpy(fresh, ptr, b->size - HEADER);
    free(ptr);
    return fresh;
}

void* calloc(size_t count, size_t size)
{
    if (size && count > (size_t)-1 / size)
    {
        return NULL;   /* count * size estouraria */
    }
    void* ptr = malloc(count * size);
    if (ptr)
    {
        memset(ptr, 0, count * size);
    }
    return ptr;
}

int malloc_check(void)
{
    /* 1. Os blocos cobrem o heap inteiro, sem buracos nem sobreposição. */
    size_t free_in_walk = 0;
    for (uint8_t* p = heap_start; p && p < heap_end;)
    {
        struct block* b = (struct block*)p;
        if ((b->magic != MAGIC_USED && b->magic != MAGIC_FREE) ||
            b->size < HEADER || b->size % ALIGNMENT || p + b->size > heap_end)
        {
            return -1;
        }
        if (b->magic == MAGIC_FREE)
        {
            free_in_walk++;
        }
        p += b->size;
    }

    /* 2. A lista livre está em ordem, só tem blocos livres e nenhum par
     *    encostado (teriam sido juntados). */
    size_t free_in_list = 0;
    for (struct block* b = free_list; b; b = b->next)
    {
        if (b->magic != MAGIC_FREE || (b->next && (b->next <= b || block_after(b) == b->next)))
        {
            return -1;
        }
        free_in_list++;
    }
    return free_in_walk == free_in_list ? 0 : -1;
}

void malloc_get_stats(struct malloc_stats* out)
{
    memset(out, 0, sizeof(*out));
    out->heap_bytes = (size_t)(heap_end - heap_start);
    for (struct block* b = free_list; b; b = b->next)
    {
        out->free_bytes += b->size;
        out->free_blocks++;
    }
}

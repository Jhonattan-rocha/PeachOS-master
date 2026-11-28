/*
 * Testes do malloc da libpeach (programs/stdlib/src/stdlib/malloc.c).
 *
 * Compilado com malloc→pl_malloc, sbrk→pl_sbrk etc. (veja o Makefile) para
 * não colidir com a libc do Linux. O sbrk falso entrega memória de uma área
 * estática, como o kernel entrega páginas do heap do processo.
 */

#include "tests/unit/test.h"
#include "stdlib/stdlib.h"
#include <setjmp.h>
#include <stdint.h>

#define ARENA_SIZE (8 * 1024 * 1024)

static uint8_t arena[ARENA_SIZE] __attribute__((aligned(4096)));
static size_t arena_used = 0;
static int sbrk_calls = 0;

void* sbrk(int increment);
void* sbrk(int increment)
{
    if (increment < 0 || arena_used + (size_t)increment > ARENA_SIZE)
    {
        return (void*)-1;
    }
    void* old = arena + arena_used;
    arena_used += (size_t)increment;
    sbrk_calls++;
    return old;
}

/* exit e print do malloc: capturamos o código para testar os erros. */
static jmp_buf on_exit_jump;
static int exit_code = -1;

void exit(int code)
{
    exit_code = code;
    longjmp(on_exit_jump, 1);
}

void print(const char* str);
void print(const char* str)
{
    (void)str;
}

/* Gerador pseudoaleatório fixo: o teste é reproduzível. */
static uint32_t rng = 12345;
static uint32_t next_random(void)
{
    rng = rng * 1103515245u + 12345u;
    return rng >> 8;
}

TEST(basic_and_alignment)
{
    CHECK(malloc(0) == NULL);
    char* a = malloc(1);
    char* b = malloc(100);
    char* c = malloc(4000);
    CHECK(a && b && c);
    CHECK((uintptr_t)a % 16 == 0 && (uintptr_t)b % 16 == 0 && (uintptr_t)c % 16 == 0);
    CHECK(a + 1 <= b - 16 && b + 100 <= c - 16);   /* sem sobreposição */
    memset(a, 1, 1);
    memset(b, 2, 100);
    memset(c, 3, 4000);
    CHECK(b[99] == 2 && c[3999] == 3);
    free(a);
    free(b);
    free(c);
    free(NULL);
    CHECK_EQ(malloc_check(), 0);
}

TEST(reuse_and_coalescing)
{
    char* a = malloc(1000);
    char* b = malloc(1000);
    char* c = malloc(1000);
    char* guard = malloc(16);   /* impede a junção com o resto do heap */

    free(a);
    free(c);
    free(b);                    /* junta a + b + c num bloco só */
    CHECK_EQ(malloc_check(), 0);

    char* big = malloc(2900);   /* só cabe porque os três foram juntados */
    CHECK(big == a);
    free(big);
    free(guard);
    CHECK_EQ(malloc_check(), 0);
}

TEST(realloc_behaviour)
{
    char* p = malloc(100);
    for (int i = 0; i < 100; i++)
    {
        p[i] = (char)i;
    }

    char* q = realloc(p, 50);              /* encolher: mesmo lugar */
    CHECK(q == p);
    char* r = realloc(q, 5000);            /* crescer: o conteúdo vem junto */
    CHECK(r != NULL);
    int same = 1;
    for (int i = 0; i < 50; i++)
    {
        same &= r[i] == (char)i;
    }
    CHECK(same);
    CHECK(realloc(r, 0) == NULL);          /* realloc(p, 0) libera */
    char* s = realloc(NULL, 10);           /* realloc(NULL, n) = malloc */
    CHECK(s != NULL);
    free(s);
    CHECK_EQ(malloc_check(), 0);
}

TEST(calloc_zeroes_and_overflow)
{
    unsigned char* dirty = malloc(256);
    memset(dirty, 0xAA, 256);
    free(dirty);
    unsigned char* z = calloc(64, 4);      /* reaproveita o bloco sujo */
    int zero = 1;
    for (int i = 0; i < 256; i++)
    {
        zero &= z[i] == 0;
    }
    CHECK(zero);
    free(z);
    CHECK(calloc((size_t)1 << 20, (size_t)1 << 20) == NULL);   /* count*size estoura */
}

/* Milhares de operações aleatórias, conferindo o conteúdo de cada bloco. */
TEST(stress)
{
    enum { SLOTS = 512, OPS = 20000 };
    static unsigned char* ptrs[SLOTS];
    static size_t sizes[SLOTS];
    int corrupt = 0;

    for (int op = 0; op < OPS; op++)
    {
        int i = (int)(next_random() % SLOTS);
        if (ptrs[i])
        {
            for (size_t k = 0; k < sizes[i]; k++)
            {
                corrupt += ptrs[i][k] != (unsigned char)i;
            }
            if (next_random() % 3 == 0)
            {
                size_t n = 1 + next_random() % 3000;
                unsigned char* q = realloc(ptrs[i], n);
                if (q)
                {
                    memset(q, i, n);
                    ptrs[i] = q;
                    sizes[i] = n;
                }
                continue;
            }
            free(ptrs[i]);
            ptrs[i] = NULL;
        }
        else
        {
            size_t n = 1 + next_random() % (next_random() % 8 ? 200 : 8000);
            ptrs[i] = malloc(n);
            if (ptrs[i])
            {
                memset(ptrs[i], i, n);
                sizes[i] = n;
            }
        }
        if (op % 1000 == 0 && malloc_check() != 0)
        {
            corrupt++;
        }
    }
    CHECK_EQ(corrupt, 0);

    for (int i = 0; i < SLOTS; i++)
    {
        free(ptrs[i]);
    }
    CHECK_EQ(malloc_check(), 0);

    /* Tudo livre de novo: os blocos se juntaram num pedaço só. */
    struct malloc_stats st;
    malloc_get_stats(&st);
    CHECK_EQ(st.free_blocks, 1);
    CHECK_EQ(st.free_bytes, st.heap_bytes);
}

TEST(out_of_memory_is_graceful)
{
    CHECK(malloc(ARENA_SIZE * 2) == NULL);
    void* p = malloc(64);
    CHECK(p != NULL);
    free(p);
}

static int expect_abort(void (*action)(void))
{
    exit_code = -1;
    if (setjmp(on_exit_jump) == 0)
    {
        action();
        return 0;   /* não abortou */
    }
    return exit_code;
}

static void double_free(void)
{
    void* p = malloc(32);
    free(p);
    free(p);
}

static void bad_pointer(void)
{
    char* p = malloc(32);
    free(p + 16);
}

static void foreign_pointer(void)
{
    static int not_from_malloc[8];
    free(&not_from_malloc[4]);
}

TEST(invalid_free_aborts)
{
    CHECK_EQ(expect_abort(double_free), 134);
    CHECK_EQ(expect_abort(bad_pointer), 134);
    CHECK_EQ(expect_abort(foreign_pointer), 134);
}

int main(void)
{
    RUN(basic_and_alignment);
    RUN(reuse_and_coalescing);
    RUN(realloc_behaviour);
    RUN(calloc_zeroes_and_overflow);
    RUN(stress);
    RUN(out_of_memory_is_graceful);
    RUN(invalid_free_aborts);   /* por último: deixa blocos para trás de propósito */
    return test_summary("malloc");
}

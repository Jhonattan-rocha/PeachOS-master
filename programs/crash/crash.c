/*
 * crash — provoca falhas de propósito para testar o isolamento do kernel.
 *
 * Em todos os casos o kernel deve encerrar SÓ este processo, mostrar o
 * motivo e devolver o controle ao shell.
 *
 *   crash null      lê o endereço 0           → Page fault
 *   crash kernel    lê a memória do kernel     → Page fault (página de supervisor)
 *   crash write     escreve no próprio código  → Page fault (somente leitura)
 *   crash div       divide por zero            → Divisao por zero
 *   crash priv      executa `cli` no ring 3    → Protecao geral
 *   crash int       chama `int 0x0D` direto    → Protecao geral (gate DPL 0)
 *   crash fpu       1.0/0.0 no x87, com a exceção desmascarada
 *                                              → Erro de ponto flutuante (#MF, 16)
 *   crash sse       1.0f/0.0f no SSE, idem     → Excecao SIMD (#XM, 19)
 *                   (o QEMU sem KVM não gera a #XM: só marca a flag no MXCSR)
 *
 * Os dois últimos só viram exceção porque o kernel liga CR0.NE e
 * CR4.OSXMMEXCPT (src/cpu/fpu.c). Numa CPU sem FXSAVE, onde o kernel
 * desliga a FPU, `crash fpu` dá "Coprocessador ausente" (#NM, 7).
 */

#include "peachos.h"
#include "stdio/stdio.h"
#include "string/string.h"

static volatile int zero = 0;

static void usage(void)
{
    print("uso: crash null|kernel|write|div|priv|int|fpu|sse\n");
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        usage();
        return 1;
    }

    const char* what = argv[1];
    printf("crash: provocando '%s'...\n", what);

    if (strcmp(what, "null") == 0)
    {
        volatile int* p = NULL;
        return *p;
    }
    if (strcmp(what, "kernel") == 0)
    {
        volatile int* kernel = (volatile int*)0x00100000;   /* início do kernel */
        return *kernel;
    }
    if (strcmp(what, "write") == 0)
    {
        volatile unsigned char* code = (volatile unsigned char*)main;
        *code = 0x90;
        return 0;
    }
    if (strcmp(what, "div") == 0)
    {
        return 10 / zero;
    }
    if (strcmp(what, "priv") == 0)
    {
        __asm__ volatile("cli");
        return 0;
    }
    if (strcmp(what, "int") == 0)
    {
        __asm__ volatile("int $0x0D");
        return 0;
    }
    if (strcmp(what, "fpu") == 0)
    {
        /* Bit ZM (2) da FCW zerado: divisão por zero deixa de dar infinito
         * em silêncio. O x87 avisa na instrução de FPU SEGUINTE (o fwait). */
        static const uint16_t fcw = 0x037F & ~0x0004;
        static volatile double one = 1.0, nothing = 0.0;
        __asm__ volatile("fldcw %0" ::"m"(fcw));
        volatile double result = one / nothing;
        __asm__ volatile("fwait");
        return (int)result;
    }
    if (strcmp(what, "sse") == 0)
    {
        /* Bit ZM (9) do MXCSR zerado; o SSE avisa na própria instrução. */
        static const uint32_t mxcsr = 0x1F80 & ~0x0200;
        static const float one = 1.0f, nothing = 0.0f;
        uint32_t after = 0;
        __asm__ volatile("ldmxcsr %1\n\tmovss %2, %%xmm0\n\tdivss %3, %%xmm0\n\tstmxcsr %0"
                         : "=m"(after)
                         : "m"(mxcsr), "m"(one), "m"(nothing));
        /* Chegou aqui: a CPU não sinalizou. O QEMU sem KVM (até a 7.2, pelo
         * menos) registra a flag ZE (bit 2) mas não implementa a #XM. */
        if (after & 0x0004)
        {
            printf("crash: a divisao por zero foi registrada (MXCSR=%x) mas nao virou\n"
                   "       excecao: este processador (ou emulador) nao gera a #XM\n",
                   (unsigned)after);
        }
        return 3;
    }

    usage();
    return 1;
}

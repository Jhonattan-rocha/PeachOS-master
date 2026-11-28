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
 */

#include "peachos.h"
#include "stdio/stdio.h"
#include "string/string.h"

static volatile int zero = 0;

static void usage(void)
{
    print("uso: crash null|kernel|write|div|priv|int\n");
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

    usage();
    return 1;
}

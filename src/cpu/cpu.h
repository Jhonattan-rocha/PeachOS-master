#ifndef PEACHOS_CPU_H
#define PEACHOS_CPU_H

/**
 * @file cpu.h
 * @brief CPUID e os registradores de controle CR0/CR4.
 *
 * Todo processador i686 (Pentium Pro em diante) tem CPUID e CR4, então não
 * há teste de "a instrução existe?".
 */

#include <stdint.h>

/* CR0 */
#define CR0_MP (1u << 1)    /* Monitor coprocessor: WAIT respeita o TS          */
#define CR0_EM (1u << 2)    /* Emulation: toda instrução de FPU vira #NM (7)    */
#define CR0_TS (1u << 3)    /* Task switched: a próxima instrução de FPU → #NM  */
#define CR0_NE (1u << 5)    /* Numeric error: erro do x87 vira a exceção 16 (#MF),
                               e não a IRQ 13 do PC antigo                       */

/* CR4 */
#define CR4_OSFXSR     (1u << 9)    /* o SO salva com FXSAVE: libera o SSE   */
#define CR4_OSXMMEXCPT (1u << 10)   /* erros do SSE viram a exceção 19 (#XM) */

/* CPUID, folha 1, EDX */
#define CPUID_EDX_FPU  (1u << 0)
#define CPUID_EDX_FXSR (1u << 24)   /* FXSAVE/FXRSTOR */
#define CPUID_EDX_SSE  (1u << 25)
#define CPUID_EDX_SSE2 (1u << 26)

static inline void cpuid(uint32_t leaf, uint32_t* a, uint32_t* b, uint32_t* c, uint32_t* d)
{
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0));
}

static inline uint32_t read_cr0(void)
{
    uint32_t value;
    __asm__ volatile("mov %%cr0, %0" : "=r"(value));
    return value;
}

static inline void write_cr0(uint32_t value)
{
    __asm__ volatile("mov %0, %%cr0" ::"r"(value) : "memory");
}

static inline uint32_t read_cr4(void)
{
    uint32_t value;
    __asm__ volatile("mov %%cr4, %0" : "=r"(value));
    return value;
}

static inline void write_cr4(uint32_t value)
{
    __asm__ volatile("mov %0, %%cr4" ::"r"(value) : "memory");
}

#endif

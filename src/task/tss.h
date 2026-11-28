#ifndef PEACHOS_TSS_H
#define PEACHOS_TSS_H

/**
 * @file tss.h
 * @brief Task State Segment (x86 32 bits).
 *
 * O PeachOS faz troca de tarefas por software; da TSS só importam ss0/esp0
 * (pilha do kernel para entradas vindas do ring 3) e iopb.
 */

#include <stdint.h>

struct tss
{
    uint32_t link;
    uint32_t esp0;   /* pilha do kernel ao entrar vindo do ring 3 */
    uint32_t ss0;    /* segmento dessa pilha                      */
    uint32_t esp1;
    uint32_t ss1;
    uint32_t esp2;
    uint32_t ss2;
    uint32_t cr3;
    uint32_t eip;
    uint32_t eflags;
    uint32_t eax;
    uint32_t ecx;
    uint32_t edx;
    uint32_t ebx;
    uint32_t esp;
    uint32_t ebp;
    uint32_t esi;
    uint32_t edi;
    uint32_t es;
    uint32_t cs;
    uint32_t ss;
    uint32_t ds;
    uint32_t fs;
    uint32_t gs;
    uint32_t ldtr;
    uint16_t trap;
    uint16_t iopb;
} __attribute__((packed));

/** Carrega o registrador de tarefa (instrução ltr). tss.asm */
void tss_load(int tss_segment);

#endif

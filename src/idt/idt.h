#ifndef PEACHOS_IDT_H
#define PEACHOS_IDT_H

/**
 * @file idt.h
 * @brief Interrupt Descriptor Table: exceções, IRQs e a syscall int 0x80.
 *
 * Todo vetor de interrupção tem um stub em idt.asm que empilha o mesmo
 * formato (struct interrupt_frame) e chama interrupt_handler() em C.
 */

#include <stdint.h>
#include <stdbool.h>

/**
 * O que está na pilha do kernel quando interrupt_handler é chamado, do
 * endereço mais baixo para o mais alto:
 *
 *   edi … eax   empilhados por `pushad` no stub
 *   int_no      empilhado pelo stub
 *   error_code  empilhado pela CPU (algumas exceções) ou 0 pelo stub
 *   ip, cs, flags                 empilhados pela CPU
 *   esp, ss                       empilhados pela CPU SÓ se veio do ring 3
 */
struct interrupt_frame
{
    uint32_t edi;
    uint32_t esi;
    uint32_t ebp;
    uint32_t reserved;   /* esp do kernel salvo pelo pushad (ignorado pelo popad) */
    uint32_t ebx;
    uint32_t edx;
    uint32_t ecx;
    uint32_t eax;

    uint32_t int_no;
    uint32_t error_code;

    uint32_t ip;
    uint32_t cs;
    uint32_t flags;
    uint32_t esp;
    uint32_t ss;
} __attribute__((packed));

typedef void (*INTERRUPT_CALLBACK_FUNCTION)(struct interrupt_frame* frame);

void idt_init(void);
void enable_interrupts(void);
void disable_interrupts(void);

/** Registra um tratador em C para o vetor @p interrupt. */
int idt_register_interrupt_callback(int interrupt, INTERRUPT_CALLBACK_FUNCTION callback);

/** true se a interrupção aconteceu enquanto um programa (ring 3) rodava. */
static inline bool interrupt_from_user(const struct interrupt_frame* frame)
{
    return (frame->cs & 3) == 3;
}

/** Chamado pelos stubs de idt.asm. */
void interrupt_handler(struct interrupt_frame* frame);

#endif

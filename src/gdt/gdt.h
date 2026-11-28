#ifndef PEACHOS_GDT_H
#define PEACHOS_GDT_H

/**
 * @file gdt.h
 * @brief Global Descriptor Table e Task State Segment.
 *
 * Em modo protegido todo acesso à memória passa por um segmento descrito na
 * GDT. O PeachOS usa o modelo "plano": todos os segmentos têm base 0 e
 * limite 4 GiB, e a proteção de verdade vem da paginação. Os segmentos
 * existem para definir o NÍVEL DE PRIVILÉGIO (ring 0 = kernel, ring 3 =
 * usuário).
 *
 *   0x00  nulo (obrigatório)
 *   0x08  código do kernel (ring 0)
 *   0x10  dados do kernel  (ring 0)
 *   0x18  código do usuário (ring 3) → seletor 0x1B (RPL 3)
 *   0x20  dados do usuário  (ring 3) → seletor 0x23 (RPL 3)
 *   0x28  TSS
 *
 * A TSS guarda SS0:ESP0, a pilha que a CPU carrega quando uma interrupção
 * ou syscall chega enquanto um programa (ring 3) está rodando.
 */

#include <stdint.h>

/** Descritor de 8 bytes no formato que a CPU lê. */
struct gdt
{
    uint16_t segment;
    uint16_t base_first;
    uint8_t base;
    uint8_t access;
    uint8_t high_flags;
    uint8_t base_24_31_bits;
} __attribute__((packed));

/** Forma "legível" de um descritor, convertida por gdt_structured_to_gdt. */
struct gdt_structured
{
    uint32_t base;
    uint32_t limit;
    uint8_t type;
};

/** Monta e carrega a GDT e a TSS. Deve ser a primeira inicialização. */
void gdt_init(void);

/** Define a pilha do kernel usada nas transições ring 3 → ring 0. */
void tss_set_kernel_stack(uint32_t esp0);

void gdt_structured_to_gdt(struct gdt* gdt, const struct gdt_structured* structured_gdt, int total_entries);

/* gdt.asm */
void gdt_load(struct gdt* gdt, int size);

#endif

#include "gdt/gdt.h"
#include "task/tss.h"
#include "config.h"
#include "kernel.h"
#include "lib/string.h"

#define ACCESS_SYSTEM_BIT 0x10   /* S = 0 → descritor de sistema (ex.: TSS) */

static struct tss tss;
static struct gdt gdt_real[PEACHOS_TOTAL_GDT_SEGMENTS];

/* Pilha usada pela CPU quando uma interrupção chega com um programa rodando.
 * O original usava 0x600000, dentro da faixa virtual dos programas (P10). */
static uint8_t kernel_interrupt_stack[PEACHOS_KERNEL_STACK_SIZE] __attribute__((aligned(16)));

static void encode_gdt_entry(uint8_t* target, struct gdt_structured source)
{
    if (source.limit > 0xFFFFF && (source.limit & 0xFFF) != 0xFFF)
    {
        panic("encode_gdt_entry: limite 0x%x nao pode ser representado", (unsigned)source.limit);
    }

    uint8_t flags;
    if (!(source.type & ACCESS_SYSTEM_BIT) && source.type != 0)
    {
        flags = 0x00;                   /* TSS: granularidade de byte, sem D/B */
    }
    else if (source.limit > 0xFFFFF)
    {
        source.limit >>= 12;
        flags = 0xC0;                   /* granularidade 4 KiB, 32 bits */
    }
    else
    {
        flags = 0x40;                   /* granularidade de byte, 32 bits */
    }

    target[0] = source.limit & 0xFF;
    target[1] = (source.limit >> 8) & 0xFF;
    target[6] = (uint8_t)(flags | ((source.limit >> 16) & 0x0F));

    target[2] = source.base & 0xFF;
    target[3] = (source.base >> 8) & 0xFF;
    target[4] = (source.base >> 16) & 0xFF;
    target[7] = (source.base >> 24) & 0xFF;

    target[5] = source.type;
}

void gdt_structured_to_gdt(struct gdt* gdt, const struct gdt_structured* structured_gdt, int total_entries)
{
    for (int i = 0; i < total_entries; i++)
    {
        encode_gdt_entry((uint8_t*)&gdt[i], structured_gdt[i]);
    }
}

void gdt_init(void)
{
    const struct gdt_structured layout[PEACHOS_TOTAL_GDT_SEGMENTS] = {
        { .base = 0, .limit = 0,          .type = 0x00 },   /* nulo                 */
        { .base = 0, .limit = 0xFFFFFFFF, .type = 0x9A },   /* código kernel, ring 0 */
        { .base = 0, .limit = 0xFFFFFFFF, .type = 0x92 },   /* dados kernel, ring 0  */
        { .base = 0, .limit = 0xFFFFFFFF, .type = 0xFA },   /* código usuário, ring 3 */
        { .base = 0, .limit = 0xFFFFFFFF, .type = 0xF2 },   /* dados usuário, ring 3  */
        { .base = (uint32_t)&tss, .limit = sizeof(tss) - 1, .type = 0x89 },  /* TSS livre */
    };

    memset(gdt_real, 0, sizeof(gdt_real));
    gdt_structured_to_gdt(gdt_real, layout, PEACHOS_TOTAL_GDT_SEGMENTS);
    gdt_load(gdt_real, sizeof(gdt_real) - 1);

    memset(&tss, 0, sizeof(tss));
    tss.ss0 = KERNEL_DATA_SELECTOR;
    tss.esp0 = (uint32_t)(kernel_interrupt_stack + sizeof(kernel_interrupt_stack));
    tss.iopb = sizeof(tss);   /* sem mapa de permissões de E/S */
    tss_load(TSS_SELECTOR);
}

void tss_set_kernel_stack(uint32_t esp0)
{
    tss.esp0 = esp0;
}

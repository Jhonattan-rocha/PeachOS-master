#include "drivers/pic.h"
#include "io/io.h"

#define PIC1_COMMAND 0x20
#define PIC1_DATA    0x21
#define PIC2_COMMAND 0xA0
#define PIC2_DATA    0xA1

#define PIC_EOI      0x20
#define ICW1_INIT    0x10   /* inicia a sequência de configuração          */
#define ICW1_ICW4    0x01   /* a sequência terá a palavra ICW4             */
#define ICW4_8086    0x01   /* modo 8086 (e não MCS-80/85)                 */

/* Escrever numa porta sem uso dá ao PIC antigo tempo para processar. */
static void io_wait(void)
{
    outb(0x80, 0);
}

void pic_init(void)
{
    /* ICW1: começa a inicialização nos dois PICs */
    outb(PIC1_COMMAND, ICW1_INIT | ICW1_ICW4); io_wait();
    outb(PIC2_COMMAND, ICW1_INIT | ICW1_ICW4); io_wait();

    /* ICW2: vetor base de cada PIC */
    outb(PIC1_DATA, PIC_IRQ_BASE);     io_wait();
    outb(PIC2_DATA, PIC_IRQ_BASE + 8); io_wait();

    /* ICW3: mestre tem escravo na IRQ 2 (bit 2); escravo tem identidade 2 */
    outb(PIC1_DATA, 1 << IRQ_CASCADE); io_wait();
    outb(PIC2_DATA, IRQ_CASCADE);      io_wait();

    /* ICW4: modo 8086 */
    outb(PIC1_DATA, ICW4_8086); io_wait();
    outb(PIC2_DATA, ICW4_8086); io_wait();

    /* Tudo mascarado; só a cascata fica liberada para o escravo funcionar. */
    outb(PIC1_DATA, (uint8_t)~(1 << IRQ_CASCADE));
    outb(PIC2_DATA, 0xFF);
}

void pic_unmask(uint8_t irq)
{
    uint16_t port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    uint8_t bit = irq < 8 ? irq : irq - 8;
    outb(port, insb(port) & (uint8_t)~(1 << bit));
}

void pic_mask(uint8_t irq)
{
    uint16_t port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    uint8_t bit = irq < 8 ? irq : irq - 8;
    outb(port, insb(port) | (uint8_t)(1 << bit));
}

void pic_send_eoi(uint8_t irq)
{
    if (irq >= 8)
    {
        outb(PIC2_COMMAND, PIC_EOI);
    }
    outb(PIC1_COMMAND, PIC_EOI);
}

int pic_is_irq_vector(int vector)
{
    return vector >= PIC_IRQ_BASE && vector < PIC_IRQ_BASE + PIC_IRQ_COUNT;
}

#include "drivers/serial.h"
#include "drivers/pic.h"
#include "io/io.h"
#include "idt/idt.h"
#include "keyboard/keyboard.h"

#define COM1          0x3F8
#define REG_DATA      0     /* com DLAB=1: divisor (byte baixo)          */
#define REG_IER       1     /* habilita interrupções / divisor (alto)    */
#define REG_FCR       2     /* controle da FIFO                          */
#define REG_LCR       3     /* formato da linha; bit 7 = DLAB            */
#define REG_MCR       4     /* controle do modem                         */
#define REG_LSR       5     /* estado da linha                           */
#define LSR_DATA_READY 0x01
#define LSR_THR_EMPTY  0x20

static bool present = false;
static bool last_was_cr = false;

static void serial_handle_interrupt(struct interrupt_frame* frame)
{
    while (insb(COM1 + REG_LSR) & LSR_DATA_READY)
    {
        char c = (char)insb(COM1 + REG_DATA);

        /* Terminais mandam '\r' no Enter; arquivos/pipes mandam '\n'.
         * Os dois viram '\n', e "\r\n" conta uma vez só. */
        if (c == '\n' && last_was_cr)
        {
            last_was_cr = false;
            continue;
        }
        last_was_cr = (c == '\r');
        if (c == '\r')
        {
            c = '\n';
        }
        else if (c == 0x7F)
        {
            c = '\b';   /* a tecla Backspace dos terminais envia DEL */
        }

        keyboard_push(c);
    }
}

void serial_init(void)
{
    outb(COM1 + REG_IER, 0x00);   /* sem interrupções durante a configuração */
    outb(COM1 + REG_LCR, 0x80);   /* DLAB = 1 para escrever o divisor        */
    outb(COM1 + REG_DATA, 0x03);  /* 115200 / 3 = 38400 baud                 */
    outb(COM1 + REG_IER, 0x00);
    outb(COM1 + REG_LCR, 0x03);   /* 8 bits, sem paridade, 1 stop bit        */
    outb(COM1 + REG_FCR, 0xC7);   /* FIFO ligada e limpa, gatilho de 14 bytes */

    /* Teste de loopback: o que enviamos deve voltar. */
    outb(COM1 + REG_MCR, 0x1E);
    outb(COM1 + REG_DATA, 0xAE);
    present = insb(COM1 + REG_DATA) == 0xAE;

    /* Modo normal: OUT2 habilita a linha de IRQ da UART. */
    outb(COM1 + REG_MCR, 0x0B);
    if (!present)
    {
        return;
    }

    idt_register_interrupt_callback(PIC_IRQ_BASE + IRQ_COM1, serial_handle_interrupt);
    outb(COM1 + REG_IER, 0x01);   /* interrupção quando chega um byte */
    pic_unmask(IRQ_COM1);
}

bool serial_present(void)
{
    return present;
}

static void serial_write_raw(char c)
{
    for (int spins = 0; spins < 100000; spins++)
    {
        if (insb(COM1 + REG_LSR) & LSR_THR_EMPTY)
        {
            break;
        }
    }
    outb(COM1 + REG_DATA, (uint8_t)c);
}

void serial_putchar(char c)
{
    if (!present)
    {
        return;
    }
    if (c == '\n')
    {
        serial_write_raw('\r');
    }
    serial_write_raw(c);
}

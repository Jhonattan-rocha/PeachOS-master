#include "drivers/serial.h"
#include "drivers/pic.h"
#include "io/io.h"
#include "idt/idt.h"
#include "keyboard/keyboard.h"
#include "peachos/keys.h"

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

/*
 * Terminais mandam as teclas especiais como sequências ANSI:
 *   ESC [ A/B/C/D        setas         ESC [ H / ESC [ F   Home / End
 *   ESC [ n ~            1/7 Home, 4/8 End, 3 Delete, 5 PgUp, 6 PgDn
 *   ESC O H/F            Home/End em alguns terminais
 * Aqui elas viram os mesmos códigos que o teclado PS/2 gera.
 */
static enum { SER_NORMAL, SER_ESC, SER_CSI } seq_state = SER_NORMAL;
static int seq_number;

static char translate_sequence(char final)
{
    switch (final)
    {
    case 'A': return (char)KEY_UP;
    case 'B': return (char)KEY_DOWN;
    case 'C': return (char)KEY_RIGHT;
    case 'D': return (char)KEY_LEFT;
    case 'H': return (char)KEY_HOME;
    case 'F': return (char)KEY_END;
    case '~':
        switch (seq_number)
        {
        case 1: case 7: return (char)KEY_HOME;
        case 4: case 8: return (char)KEY_END;
        case 3: return (char)KEY_DELETE;
        case 5: return (char)KEY_PGUP;
        case 6: return (char)KEY_PGDN;
        }
        return 0;
    default:
        return 0;
    }
}

/* Devolve true se o byte fez parte de uma sequência de escape. */
static bool serial_handle_escape(char c)
{
    if (seq_state == SER_ESC)
    {
        if (c == '[' || c == 'O')
        {
            seq_state = SER_CSI;
            seq_number = 0;
            return true;
        }
        seq_state = SER_NORMAL;
        keyboard_push(KEY_ESC);   /* era só a tecla Esc */
        return false;
    }
    if (seq_state == SER_CSI)
    {
        if (c >= '0' && c <= '9')
        {
            seq_number = seq_number * 10 + (c - '0');
            return true;
        }
        seq_state = SER_NORMAL;
        keyboard_push(translate_sequence(c));
        return true;
    }
    if (c == KEY_ESC)
    {
        seq_state = SER_ESC;
        return true;
    }
    return false;
}

static void serial_handle_interrupt(struct interrupt_frame* frame)
{
    while (insb(COM1 + REG_LSR) & LSR_DATA_READY)
    {
        char c = (char)insb(COM1 + REG_DATA);
        if (serial_handle_escape(c))
        {
            continue;
        }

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

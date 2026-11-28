#include "video/terminal.h"
#include "io/io.h"
#include "lib/string.h"

#define VGA_MEMORY     ((volatile uint16_t*)0xB8000)
#define VGA_CRTC_INDEX 0x3D4
#define VGA_CRTC_DATA  0x3D5
#define TAB_WIDTH 4

static uint16_t row = 0;
static uint16_t col = 0;
static uint8_t color = TERMINAL_DEFAULT_COLOR;

static inline uint16_t vga_entry(char c, uint8_t attr)
{
    return (uint16_t)((uint16_t)attr << 8 | (uint8_t)c);
}

static void update_cursor(void)
{
    uint16_t pos = (uint16_t)(row * VGA_WIDTH + col);
    outb(VGA_CRTC_INDEX, 0x0F);
    outb(VGA_CRTC_DATA, (uint8_t)(pos & 0xFF));
    outb(VGA_CRTC_INDEX, 0x0E);
    outb(VGA_CRTC_DATA, (uint8_t)(pos >> 8));
}

static void clear_row(uint16_t y)
{
    for (uint16_t x = 0; x < VGA_WIDTH; x++)
    {
        VGA_MEMORY[y * VGA_WIDTH + x] = vga_entry(' ', color);
    }
}

/* Sobe todas as linhas uma posição e limpa a última. O código original
 * não rolava: o texto continuava sendo escrito abaixo da tela (bug B05). */
static void scroll(void)
{
    for (uint16_t y = 1; y < VGA_HEIGHT; y++)
    {
        for (uint16_t x = 0; x < VGA_WIDTH; x++)
        {
            VGA_MEMORY[(y - 1) * VGA_WIDTH + x] = VGA_MEMORY[y * VGA_WIDTH + x];
        }
    }
    clear_row(VGA_HEIGHT - 1);
}

static void newline(void)
{
    col = 0;
    if (++row >= VGA_HEIGHT)
    {
        scroll();
        row = VGA_HEIGHT - 1;
    }
}

void terminal_init(void)
{
    /* Cursor em formato de sublinhado (linhas 14 e 15 da célula). */
    outb(VGA_CRTC_INDEX, 0x0A);
    outb(VGA_CRTC_DATA, (uint8_t)((insb(VGA_CRTC_DATA) & 0xC0) | 14));
    outb(VGA_CRTC_INDEX, 0x0B);
    outb(VGA_CRTC_DATA, (uint8_t)((insb(VGA_CRTC_DATA) & 0xE0) | 15));
    terminal_clear();
}

void terminal_clear(void)
{
    for (uint16_t y = 0; y < VGA_HEIGHT; y++)
    {
        clear_row(y);
    }
    row = 0;
    col = 0;
    update_cursor();
}

void terminal_putchar(char c)
{
    switch (c)
    {
    case '\n':
        newline();
        break;

    case '\r':
        col = 0;
        break;

    case '\b':
        /* Volta uma célula (inclusive para a linha anterior) e apaga.
         * O original fazia `col -= 1` com col == 0 num uint16_t (bug B06). */
        if (col > 0)
        {
            col--;
        }
        else if (row > 0)
        {
            row--;
            col = VGA_WIDTH - 1;
        }
        VGA_MEMORY[row * VGA_WIDTH + col] = vga_entry(' ', color);
        break;

    case '\t':
        do
        {
            terminal_putchar(' ');
        } while (col % TAB_WIDTH);
        return;

    default:
        VGA_MEMORY[row * VGA_WIDTH + col] = vga_entry(c, color);
        if (++col >= VGA_WIDTH)
        {
            newline();
        }
        break;
    }
    update_cursor();
}

void terminal_set_color(uint8_t new_color)
{
    color = new_color;
}

uint8_t terminal_get_color(void)
{
    return color;
}

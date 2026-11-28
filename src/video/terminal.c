#include "video/terminal.h"
#include "io/io.h"
#include "lib/string.h"

#define VGA_CRTC_INDEX 0x3D4
#define VGA_CRTC_DATA  0x3D5
#define TAB_WIDTH 4
#define MAX_PARAMS 4

static volatile uint16_t* vga = (volatile uint16_t*)0xB8000;
static uint16_t row = 0;
static uint16_t col = 0;
static uint8_t color = TERMINAL_DEFAULT_COLOR;

/* Sequências ANSI (ESC [ parâmetros letra): estado do interpretador. */
static enum { ST_NORMAL, ST_ESC, ST_CSI } esc_state = ST_NORMAL;
static int params[MAX_PARAMS];
static int param_count;
static bool bright = false;

void terminal_use_buffer(uint16_t* buffer)
{
    vga = buffer;
}

static inline uint16_t vga_entry(char c, uint8_t attr)
{
    return (uint16_t)((uint16_t)attr << 8 | (uint8_t)c);
}

static void update_cursor(void)
{
#ifndef PEACHOS_HOST_TEST
    uint16_t pos = (uint16_t)(row * VGA_WIDTH + col);
    outb(VGA_CRTC_INDEX, 0x0F);
    outb(VGA_CRTC_DATA, (uint8_t)(pos & 0xFF));
    outb(VGA_CRTC_INDEX, 0x0E);
    outb(VGA_CRTC_DATA, (uint8_t)(pos >> 8));
#endif
}

static void clear_cells(uint16_t from, uint16_t to)
{
    for (uint16_t i = from; i < to; i++)
    {
        vga[i] = vga_entry(' ', color);
    }
}

static void clear_row(uint16_t y)
{
    clear_cells((uint16_t)(y * VGA_WIDTH), (uint16_t)((y + 1) * VGA_WIDTH));
}

/* Sobe todas as linhas uma posição e limpa a última. O código original
 * não rolava: o texto continuava sendo escrito abaixo da tela (bug B05). */
static void scroll(void)
{
    for (uint16_t i = 0; i < (VGA_HEIGHT - 1) * VGA_WIDTH; i++)
    {
        vga[i] = vga[i + VGA_WIDTH];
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
#ifndef PEACHOS_HOST_TEST
    /* Cursor em formato de sublinhado (linhas 14 e 15 da célula). */
    outb(VGA_CRTC_INDEX, 0x0A);
    outb(VGA_CRTC_DATA, (uint8_t)((insb(VGA_CRTC_DATA) & 0xC0) | 14));
    outb(VGA_CRTC_INDEX, 0x0B);
    outb(VGA_CRTC_DATA, (uint8_t)((insb(VGA_CRTC_DATA) & 0xE0) | 15));
#endif
    color = TERMINAL_DEFAULT_COLOR;
    bright = false;
    esc_state = ST_NORMAL;
    terminal_clear();
}

void terminal_clear(void)
{
    clear_cells(0, VGA_WIDTH * VGA_HEIGHT);
    row = 0;
    col = 0;
    update_cursor();
}

/* ---------------------------------------------------------------------------
 * ANSI → VGA
 *
 * Os programas escrevem sequências ANSI (as mesmas que um terminal Linux
 * entende). A serial as repassa ao terminal do host; aqui elas são
 * interpretadas para a tela VGA. Assim os dois lados ficam iguais.
 * ------------------------------------------------------------------------- */

/* Ordem ANSI (preto, vermelho, verde, amarelo, azul, magenta, ciano, branco)
 * → ordem da paleta VGA. */
static const uint8_t ansi_to_vga[8] = {
    VGA_BLACK, VGA_RED, VGA_GREEN, VGA_BROWN, VGA_BLUE, VGA_MAGENTA, VGA_CYAN, VGA_LIGHT_GREY
};

static int param_or(int index, int fallback)
{
    return (index < param_count && params[index] > 0) ? params[index] : fallback;
}

static void apply_sgr(void)
{
    if (param_count == 0)
    {
        param_count = 1;
        params[0] = 0;
    }
    for (int i = 0; i < param_count; i++)
    {
        int p = params[i];
        uint8_t fg = color & 0x0F;
        uint8_t bg = (uint8_t)(color >> 4);
        if (p == 0)
        {
            fg = TERMINAL_DEFAULT_COLOR & 0x0F;
            bg = TERMINAL_DEFAULT_COLOR >> 4;
            bright = false;
        }
        else if (p == 1)
        {
            bright = true;
            fg |= 0x08;
        }
        else if (p == 22)
        {
            bright = false;
            fg &= 0x07;
        }
        else if (p >= 30 && p <= 37)
        {
            fg = (uint8_t)(ansi_to_vga[p - 30] | (bright ? 0x08 : 0));
        }
        else if (p == 39)
        {
            fg = TERMINAL_DEFAULT_COLOR & 0x0F;
        }
        else if (p >= 40 && p <= 47)
        {
            bg = ansi_to_vga[p - 40];
        }
        else if (p == 49)
        {
            bg = TERMINAL_DEFAULT_COLOR >> 4;
        }
        else if (p >= 90 && p <= 97)
        {
            fg = (uint8_t)(ansi_to_vga[p - 90] | 0x08);
        }
        color = VGA_COLOR(fg, bg);
    }
}

static void execute_csi(char final)
{
    int n = param_or(0, 1);
    switch (final)
    {
    case 'A': row = (uint16_t)(row >= n ? row - n : 0); break;
    case 'B': row = (uint16_t)(row + n < VGA_HEIGHT ? row + n : VGA_HEIGHT - 1); break;
    case 'C': col = (uint16_t)(col + n < VGA_WIDTH ? col + n : VGA_WIDTH - 1); break;
    case 'D': col = (uint16_t)(col >= n ? col - n : 0); break;
    case 'H':
    case 'f':
    {
        int r = param_or(0, 1), c = param_or(1, 1);
        row = (uint16_t)(r <= VGA_HEIGHT ? r - 1 : VGA_HEIGHT - 1);
        col = (uint16_t)(c <= VGA_WIDTH ? c - 1 : VGA_WIDTH - 1);
        break;
    }
    case 'J':
        if (param_or(0, 0) == 2)
        {
            clear_cells(0, VGA_WIDTH * VGA_HEIGHT);
        }
        else
        {
            clear_cells((uint16_t)(row * VGA_WIDTH + col), VGA_WIDTH * VGA_HEIGHT);
        }
        break;
    case 'K':
        if (param_or(0, 0) == 2)
        {
            clear_row(row);
        }
        else
        {
            clear_cells((uint16_t)(row * VGA_WIDTH + col), (uint16_t)((row + 1) * VGA_WIDTH));
        }
        break;
    case 'm':
        apply_sgr();
        break;
    default:
        break;   /* sequência que não conhecemos: ignorada */
    }
}

/* Devolve true se o caractere fez parte de uma sequência ANSI. */
static bool handle_escape(char c)
{
    if (esc_state == ST_ESC)
    {
        if (c == '[')
        {
            esc_state = ST_CSI;
            param_count = 0;
            memset(params, 0, sizeof(params));
        }
        else
        {
            esc_state = ST_NORMAL;
        }
        return true;
    }

    if (esc_state == ST_CSI)
    {
        if (c >= '0' && c <= '9')
        {
            if (param_count == 0)
            {
                param_count = 1;
            }
            int* p = &params[param_count - 1];
            if (*p < 1000)
            {
                *p = *p * 10 + (c - '0');
            }
        }
        else if (c == ';')
        {
            if (param_count == 0)
            {
                param_count = 1;
            }
            if (param_count < MAX_PARAMS)
            {
                param_count++;
            }
        }
        else if (c == '?')
        {
            /* modos privados (ex.: ESC[?25l): ignorados */
        }
        else
        {
            execute_csi(c);
            esc_state = ST_NORMAL;
            update_cursor();
        }
        return true;
    }

    if (c == 0x1B)
    {
        esc_state = ST_ESC;
        return true;
    }
    return false;
}

void terminal_putchar(char c)
{
    if (handle_escape(c))
    {
        return;
    }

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
        vga[row * VGA_WIDTH + col] = vga_entry(' ', color);
        break;

    case '\t':
        do
        {
            terminal_putchar(' ');
        } while (col % TAB_WIDTH);
        return;

    default:
        vga[row * VGA_WIDTH + col] = vga_entry(c, color);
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

void terminal_get_cursor(uint16_t* out_row, uint16_t* out_col)
{
    *out_row = row;
    *out_col = col;
}

/* Testes do terminal VGA (src/video/terminal.c), desenhando num buffer comum. */

#include "tests/unit/test.h"
#include "video/terminal.h"
#include <stdint.h>

static uint16_t screen[VGA_WIDTH * VGA_HEIGHT];

static void put(const char* s)
{
    while (*s)
    {
        terminal_putchar(*s++);
    }
}

static char char_at(int row, int col)
{
    return (char)(screen[row * VGA_WIDTH + col] & 0xFF);
}

static uint8_t color_at(int row, int col)
{
    return (uint8_t)(screen[row * VGA_WIDTH + col] >> 8);
}

static void cursor_is(int row, int col)
{
    uint16_t r, c;
    terminal_get_cursor(&r, &c);
    CHECK_EQ(r, row);
    CHECK_EQ(c, col);
}

static void fresh(void)
{
    terminal_use_buffer(screen);
    terminal_init();
}

TEST(text_and_newline)
{
    fresh();
    put("ab\ncd");
    CHECK(char_at(0, 0) == 'a' && char_at(0, 1) == 'b');
    CHECK(char_at(1, 0) == 'c' && char_at(1, 1) == 'd');
    CHECK_EQ(color_at(0, 0), TERMINAL_DEFAULT_COLOR);
    cursor_is(1, 2);
}

TEST(wraps_and_scrolls)
{
    fresh();
    for (int i = 0; i < VGA_HEIGHT; i++)
    {
        terminal_putchar((char)('A' + i));
        terminal_putchar('\n');
    }
    /* 25 linhas + 25 quebras: a primeira ('A') saiu pelo topo. */
    CHECK(char_at(0, 0) == 'B');
    CHECK(char_at(VGA_HEIGHT - 2, 0) == 'A' + VGA_HEIGHT - 1);
    cursor_is(VGA_HEIGHT - 1, 0);

    fresh();
    for (int i = 0; i < VGA_WIDTH + 3; i++)
    {
        terminal_putchar('x');
    }
    cursor_is(1, 3);    /* quebrou a linha sozinho */
}

/* B06: backspace na coluna 0 voltava para a coluna 65535. */
TEST(backspace_across_rows)
{
    fresh();
    put("ab\n");
    terminal_putchar('\b');
    cursor_is(0, VGA_WIDTH - 1);
    put("\b\b");
    cursor_is(0, VGA_WIDTH - 3);
}

TEST(ansi_cursor_movement)
{
    fresh();
    put("hello");
    put("\x1b[3D");
    cursor_is(0, 2);
    put("XY");
    CHECK(char_at(0, 2) == 'X' && char_at(0, 3) == 'Y' && char_at(0, 4) == 'o');
    put("\x1b[99D");               /* não passa da coluna 0 */
    cursor_is(0, 0);
    put("\x1b[C");                 /* sem número = 1 */
    cursor_is(0, 1);
    put("\x1b[5;10H");             /* linha 5, coluna 10 (contando de 1) */
    cursor_is(4, 9);
    put("\x1b[H");
    cursor_is(0, 0);
}

TEST(ansi_erase)
{
    fresh();
    put("0123456789");
    put("\x1b[4D\x1b[K");          /* apaga do cursor até o fim da linha */
    CHECK(char_at(0, 5) == '5' && char_at(0, 6) == ' ' && char_at(0, 9) == ' ');
    put("\n linha 2");
    put("\x1b[2J");                /* limpa a tela */
    CHECK(char_at(0, 0) == ' ' && char_at(1, 1) == ' ');
}

TEST(ansi_colors)
{
    fresh();
    put("\x1b[31mR\x1b[0mN\x1b[1;34mB\x1b[0m\x1b[42mG");
    CHECK_EQ(color_at(0, 0), VGA_COLOR(VGA_RED, VGA_BLACK));
    CHECK_EQ(color_at(0, 1), TERMINAL_DEFAULT_COLOR);
    CHECK_EQ(color_at(0, 2), VGA_COLOR(VGA_LIGHT_BLUE, VGA_BLACK));
    CHECK_EQ(color_at(0, 3), VGA_COLOR(VGA_LIGHT_GREY, VGA_GREEN));
    CHECK(char_at(0, 0) == 'R' && char_at(0, 3) == 'G');
}

TEST(unknown_sequences_are_ignored)
{
    fresh();
    put("a\x1b[?25lb\x1b[5zc\x1bXd");   /* modo privado, letra desconhecida, ESC solto */
    CHECK(char_at(0, 0) == 'a' && char_at(0, 1) == 'b' && char_at(0, 2) == 'c');
    CHECK(char_at(0, 3) == 'd');        /* ESC + 'X' some; o 'd' é texto normal */
    cursor_is(0, 4);
}

int main(void)
{
    RUN(text_and_newline);
    RUN(wraps_and_scrolls);
    RUN(backspace_across_rows);
    RUN(ansi_cursor_movement);
    RUN(ansi_erase);
    RUN(ansi_colors);
    RUN(unknown_sequences_are_ignored);
    return test_summary("terminal");
}

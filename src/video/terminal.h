#ifndef PEACHOS_VIDEO_TERMINAL_H
#define PEACHOS_VIDEO_TERMINAL_H

/**
 * @file terminal.h
 * @brief Terminal de texto VGA 80x25 com rolagem e cursor de hardware.
 *
 * Cada célula da memória de vídeo (0xB8000) tem 2 bytes: o caractere
 * (código de página CP437, não UTF-8!) e o atributo de cor
 * (4 bits de fundo, 4 bits de frente).
 */

#include <stdint.h>

#define VGA_WIDTH  80
#define VGA_HEIGHT 25

enum vga_color
{
    VGA_BLACK = 0, VGA_BLUE, VGA_GREEN, VGA_CYAN, VGA_RED, VGA_MAGENTA,
    VGA_BROWN, VGA_LIGHT_GREY, VGA_DARK_GREY, VGA_LIGHT_BLUE, VGA_LIGHT_GREEN,
    VGA_LIGHT_CYAN, VGA_LIGHT_RED, VGA_LIGHT_MAGENTA, VGA_YELLOW, VGA_WHITE
};

#define VGA_COLOR(fg, bg) ((uint8_t)((bg) << 4 | (fg)))
#define TERMINAL_DEFAULT_COLOR VGA_COLOR(VGA_LIGHT_GREY, VGA_BLACK)

void terminal_init(void);
void terminal_clear(void);

/** Escreve um caractere tratando '\n', '\r', '\b' (apaga) e '\t'. */
void terminal_putchar(char c);

void terminal_set_color(uint8_t color);
uint8_t terminal_get_color(void);

#endif

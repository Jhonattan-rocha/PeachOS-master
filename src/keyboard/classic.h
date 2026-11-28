#ifndef PEACHOS_CLASSIC_KEYBOARD_H
#define PEACHOS_CLASSIC_KEYBOARD_H

/**
 * @file classic.h
 * @brief Teclado PS/2 (controlador 8042), conjunto de scancodes 1.
 *
 * Cada tecla gera um "make code" ao ser pressionada e o mesmo código com o
 * bit 7 ligado ("break code") ao ser solta. Teclas estendidas (setas, Ctrl
 * direito...) chegam precedidas do byte 0xE0.
 */

#define PS2_PORT                       0x64
#define PS2_COMMAND_ENABLE_FIRST_PORT  0xAE
#define KEYBOARD_INPUT_PORT            0x60

#define CLASSIC_KEYBOARD_KEY_RELEASED  0x80
#define CLASSIC_KEYBOARD_EXTENDED      0xE0
#define CLASSIC_KEYBOARD_CAPSLOCK      0x3A
#define CLASSIC_KEYBOARD_LEFT_SHIFT    0x2A
#define CLASSIC_KEYBOARD_RIGHT_SHIFT   0x36
#define CLASSIC_KEYBOARD_CTRL          0x1D

struct keyboard* classic_init(void);

#endif

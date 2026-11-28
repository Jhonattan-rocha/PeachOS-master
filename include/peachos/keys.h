#ifndef PEACHOS_ABI_KEYS_H
#define PEACHOS_ABI_KEYS_H

/**
 * @file keys.h
 * @brief Códigos das teclas especiais entregues por getkey/read (ABI).
 *
 * Caracteres normais chegam como ASCII. Teclas sem ASCII usam a faixa
 * 0x80–0x8F, venham do teclado PS/2 (scancodes com prefixo 0xE0) ou da
 * serial (sequências ANSI como ESC [ A).
 */

#define KEY_UP      0x80
#define KEY_DOWN    0x81
#define KEY_LEFT    0x82
#define KEY_RIGHT   0x83
#define KEY_HOME    0x84
#define KEY_END     0x85
#define KEY_DELETE  0x86
#define KEY_PGUP    0x87
#define KEY_PGDN    0x88

/* Teclas de controle comuns (ASCII) */
#define KEY_CTRL(c) ((c) & 0x1F)   /* KEY_CTRL('a') = 0x01 */
#define KEY_ESC     0x1B

#endif

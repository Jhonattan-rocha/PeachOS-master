#include "keyboard/classic.h"
#include "keyboard/keyboard.h"
#include "drivers/pic.h"
#include "idt/idt.h"
#include "io/io.h"
#include "lib/ctype.h"
#include "peachos/keys.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

static bool shift_pressed = false;
static bool ctrl_pressed = false;
static bool extended = false;

static int classic_keyboard_init(void);
static void classic_keyboard_handle_interrupt(struct interrupt_frame* frame);

/* Scancodes 0x00–0x53 (conjunto 1, layout americano). Enter vira '\n'. */
static const uint8_t scan_set_one[] = {
    0x00, 0x1B, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=',
    '\b', '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']',
    '\n', 0x00, 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0x00, '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0x00, '*',
    0x00, ' ', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, '7', '8', '9', '-', '4', '5', '6', '+', '1', '2', '3',
    '0', '.'
};

static const uint8_t scan_set_one_shift[] = {
    0x00, 0x1B, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+',
    '\b', '\t', 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}',
    '\n', 0x00, 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~',
    0x00, '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0x00, '*',
    0x00, ' ', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, '7', '8', '9', '-', '4', '5', '6', '+', '1', '2', '3',
    '0', '.'
};

static struct keyboard classic_keyboard = {
    .name = { "Classic" },
    .init = classic_keyboard_init,
};

static int classic_keyboard_init(void)
{
    idt_register_interrupt_callback(PIC_IRQ_BASE + IRQ_KEYBOARD, classic_keyboard_handle_interrupt);
    keyboard_set_capslock(&classic_keyboard, KEYBOARD_CAPS_LOCK_OFF);
    outb(PS2_PORT, PS2_COMMAND_ENABLE_FIRST_PORT);
    pic_unmask(IRQ_KEYBOARD);
    return 0;
}

static char scancode_to_char(uint8_t scancode)
{
    if (scancode >= sizeof(scan_set_one))
    {
        return 0;
    }

    char c = (char)(shift_pressed ? scan_set_one_shift[scancode] : scan_set_one[scancode]);

    /* Caps Lock inverte só as letras (com Shift junto, volta a minúscula). */
    if (keyboard_get_capslock(&classic_keyboard) == KEYBOARD_CAPS_LOCK_ON && pl_isalpha(c))
    {
        c = (char)(pl_isupper(c) ? pl_tolower(c) : pl_toupper(c));
    }

    /* Ctrl+letra → código de controle (Ctrl+C = 0x03, Ctrl+D = 0x04...). */
    if (ctrl_pressed && pl_isalpha(c))
    {
        c = (char)(pl_tolower(c) & 0x1F);
    }
    return c;
}

/*
 * Uma leitura da porta 0x60 por interrupção. O original lia duas vezes
 * "para limpar a fila" e perdia o segundo scancode quando havia dois (K01).
 */
static void classic_keyboard_handle_interrupt(struct interrupt_frame* frame)
{
    uint8_t scancode = insb(KEYBOARD_INPUT_PORT);

    if (scancode == CLASSIC_KEYBOARD_EXTENDED)
    {
        extended = true;
        return;
    }

    bool released = scancode & CLASSIC_KEYBOARD_KEY_RELEASED;
    uint8_t code = scancode & 0x7F;
    bool was_extended = extended;
    extended = false;

    if (code == CLASSIC_KEYBOARD_LEFT_SHIFT || code == CLASSIC_KEYBOARD_RIGHT_SHIFT)
    {
        shift_pressed = !released;
        return;
    }
    if (code == CLASSIC_KEYBOARD_CTRL)   /* esquerdo ou direito (0xE0 0x1D) */
    {
        ctrl_pressed = !released;
        return;
    }
    if (released)
    {
        return;
    }
    if (code == CLASSIC_KEYBOARD_CAPSLOCK)
    {
        KEYBOARD_CAPS_LOCK_STATE old = keyboard_get_capslock(&classic_keyboard);
        keyboard_set_capslock(&classic_keyboard,
                              old == KEYBOARD_CAPS_LOCK_ON ? KEYBOARD_CAPS_LOCK_OFF : KEYBOARD_CAPS_LOCK_ON);
        return;
    }
    if (was_extended)
    {
        /* Teclas estendidas (prefixo 0xE0) → códigos de peachos/keys.h */
        static const struct { uint8_t scancode; uint8_t key; } extended_keys[] = {
            { 0x48, KEY_UP },   { 0x50, KEY_DOWN }, { 0x4B, KEY_LEFT }, { 0x4D, KEY_RIGHT },
            { 0x47, KEY_HOME }, { 0x4F, KEY_END },  { 0x53, KEY_DELETE },
            { 0x49, KEY_PGUP }, { 0x51, KEY_PGDN }, { 0x1C, '\n' },   /* Enter do teclado numérico */
        };
        for (size_t i = 0; i < sizeof(extended_keys) / sizeof(extended_keys[0]); i++)
        {
            if (extended_keys[i].scancode == code)
            {
                keyboard_push((char)extended_keys[i].key);
            }
        }
        return;
    }

    keyboard_push(scancode_to_char(code));
}

struct keyboard* classic_init(void)
{
    return &classic_keyboard;
}

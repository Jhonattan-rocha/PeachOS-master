#ifndef PEACHOS_KEYBOARD_H
#define PEACHOS_KEYBOARD_H

/**
 * @file keyboard.h
 * @brief Camada genérica de teclado.
 *
 * Drivers (o teclado PS/2 "clássico", a porta serial) chamam
 * keyboard_push() com caracteres já traduzidos. Cada caractere vai para o
 * buffer do processo em PRIMEIRO PLANO, que é acordado se estava bloqueado
 * esperando tecla. Ctrl+C (0x03) encerra o processo em primeiro plano.
 */

#define KEYBOARD_CAPS_LOCK_ON  1
#define KEYBOARD_CAPS_LOCK_OFF 0

#define KEY_CTRL_C 0x03

typedef int KEYBOARD_CAPS_LOCK_STATE;
struct process;

typedef int (*KEYBOARD_INIT_FUNCTION)(void);

struct keyboard
{
    KEYBOARD_INIT_FUNCTION init;
    char name[20];
    KEYBOARD_CAPS_LOCK_STATE capslock_state;
    struct keyboard* next;
};

void keyboard_init(void);
int keyboard_insert(struct keyboard* keyboard);

/** Entrega um caractere ao processo em primeiro plano. */
void keyboard_push(char c);

/** Retira o próximo caractere do buffer do processo, ou 0 se vazio. */
char keyboard_pop(struct process* process);

void keyboard_set_capslock(struct keyboard* keyboard, KEYBOARD_CAPS_LOCK_STATE state);
KEYBOARD_CAPS_LOCK_STATE keyboard_get_capslock(struct keyboard* keyboard);

#endif

#ifndef PEACHOS_DRIVERS_SERIAL_H
#define PEACHOS_DRIVERS_SERIAL_H

/**
 * @file serial.h
 * @brief Porta serial COM1 (UART 16550).
 *
 * A serial é o "segundo terminal" do PeachOS: tudo que vai para a tela
 * também sai aqui, e o que chega por ela é tratado como teclado. No QEMU,
 * `-serial stdio` liga a COM1 ao terminal — é assim que os testes de
 * integração conversam com o shell.
 */

#include <stdbool.h>

/** Configura 38400 baud, 8N1, FIFO e interrupção de recepção (IRQ 4). */
void serial_init(void);

/** true se a UART respondeu no teste de loopback durante a inicialização. */
bool serial_present(void);

/** Envia um caractere (converte '\n' em "\r\n"). */
void serial_putchar(char c);

#endif

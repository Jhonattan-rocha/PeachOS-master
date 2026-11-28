#ifndef PEACHOS_DRIVERS_POWER_H
#define PEACHOS_DRIVERS_POWER_H

/**
 * @file power.h
 * @brief Desligar e reiniciar a máquina.
 */

/** Desliga via ACPI (portas usadas pelo QEMU, Bochs e VirtualBox). */
void power_off(void) __attribute__((noreturn));

/** Reinicia pulsando a linha de reset do controlador de teclado 8042. */
void power_reboot(void) __attribute__((noreturn));

/**
 * Encerra o QEMU com um código de saída via isa-debug-exit (porta 0xF4).
 * O QEMU sai com (code << 1) | 1. Sem o dispositivo, não faz nada.
 */
void power_qemu_exit(unsigned char code);

#endif

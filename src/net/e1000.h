#ifndef PEACHOS_E1000_H
#define PEACHOS_E1000_H

/**
 * @file e1000.h
 * @brief Driver da Intel 8254x (e1000), a placa de rede que o QEMU emula.
 *
 * Referência: "PCI/PCI-X Family of Gigabit Ethernet Controllers Software
 * Developer's Manual" (Intel, 317453), capítulos 3 (recepção e envio),
 * 13 (registradores) e 14 (inicialização).
 */

#include "drivers/pci.h"
#include "net/net.h"

/**
 * Procura a placa no PCI, prepara os anéis de recepção e envio, liga a IRQ
 * e entrega a placa à pilha (net_init). 0, ou -ENODEV se não houver placa.
 */
int e1000_init(void);

/** O dispositivo PCI encontrado (para o boot mostrar onde está). */
const struct pci_device* e1000_pci(void);

/** Quantas interrupções a placa gerou (diagnóstico). */
uint32_t e1000_interrupts(void);

#endif

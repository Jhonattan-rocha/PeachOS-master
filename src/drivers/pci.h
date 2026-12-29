#ifndef PEACHOS_PCI_H
#define PEACHOS_PCI_H

/**
 * @file pci.h
 * @brief O barramento PCI: quais dispositivos existem e onde estão.
 *
 * Cada função PCI tem 256 bytes de "espaço de configuração" com o
 * fabricante (vendor), o modelo (device), a classe, os BARs (onde ficam os
 * registradores do dispositivo na memória ou nas portas de E/S) e a linha de
 * IRQ. Esse espaço é lido pelo "mecanismo 1": escreve-se o endereço na
 * porta 0xCF8 e lê-se o valor na 0xCFC.
 *
 *   endereço = 1 << 31 | barramento << 16 | slot << 11 | função << 8 | deslocamento
 */

#include <stdint.h>
#include <stdbool.h>

#define PCI_MAX_DEVICES 32

/* Deslocamentos no espaço de configuração */
#define PCI_VENDOR_ID    0x00
#define PCI_DEVICE_ID    0x02
#define PCI_COMMAND      0x04
#define PCI_CLASS        0x0B
#define PCI_SUBCLASS     0x0A
#define PCI_HEADER_TYPE  0x0E
#define PCI_BAR0         0x10
#define PCI_IRQ_LINE     0x3C

#define PCI_COMMAND_MEMORY     (1u << 1)   /* responde a acessos de memória (MMIO) */
#define PCI_COMMAND_BUS_MASTER (1u << 2)   /* pode fazer DMA                      */

struct pci_device
{
    uint8_t bus, slot, func;
    uint16_t vendor, device;
    uint8_t class_code, subclass;
    uint8_t irq;           /* linha de IRQ no PIC, configurada pela BIOS */
    uint32_t bar[6];
};

/** Percorre os barramentos e guarda o que encontrar. Devolve quantos. */
int pci_init(void);

int pci_count(void);
const struct pci_device* pci_get(int index);

/** O primeiro dispositivo com esse fabricante e modelo, ou NULL. */
const struct pci_device* pci_find(uint16_t vendor, uint16_t device);

uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
void pci_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value);

/** Liga o acesso por memória e o DMA (bus master) do dispositivo. */
void pci_enable(const struct pci_device* dev);

#endif

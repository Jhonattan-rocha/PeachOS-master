#include "drivers/pci.h"
#include "io/io.h"
#include "lib/string.h"

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA    0xCFC

static struct pci_device devices[PCI_MAX_DEVICES];
static int device_count;

static uint32_t config_address(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    return 0x80000000u | (uint32_t)bus << 16 | (uint32_t)(slot & 0x1F) << 11 |
           (uint32_t)(func & 0x07) << 8 | (offset & 0xFC);
}

uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    outl(PCI_CONFIG_ADDRESS, config_address(bus, slot, func, offset));
    return insl(PCI_CONFIG_DATA);
}

void pci_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value)
{
    outl(PCI_CONFIG_ADDRESS, config_address(bus, slot, func, offset));
    outl(PCI_CONFIG_DATA, value);
}

/* Um byte/word do espaço de configuração (a leitura é sempre de 32 bits). */
static uint32_t read_field(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, int bytes)
{
    uint32_t value = pci_read32(bus, slot, func, offset) >> ((offset & 3) * 8);
    return bytes == 1 ? value & 0xFF : value & 0xFFFF;
}

static void add_function(uint8_t bus, uint8_t slot, uint8_t func)
{
    if (device_count == PCI_MAX_DEVICES)
    {
        return;
    }
    struct pci_device* d = &devices[device_count++];
    memset(d, 0, sizeof(*d));
    d->bus = bus;
    d->slot = slot;
    d->func = func;
    d->vendor = (uint16_t)read_field(bus, slot, func, PCI_VENDOR_ID, 2);
    d->device = (uint16_t)read_field(bus, slot, func, PCI_DEVICE_ID, 2);
    d->class_code = (uint8_t)read_field(bus, slot, func, PCI_CLASS, 1);
    d->subclass = (uint8_t)read_field(bus, slot, func, PCI_SUBCLASS, 1);
    d->irq = (uint8_t)read_field(bus, slot, func, PCI_IRQ_LINE, 1);
    for (int i = 0; i < 6; i++)
    {
        d->bar[i] = pci_read32(bus, slot, func, (uint8_t)(PCI_BAR0 + 4 * i));
    }
}

int pci_init(void)
{
    device_count = 0;
    /* Força bruta: 256 barramentos × 32 slots. Um slot vazio responde
     * 0xFFFF como fabricante; só os multifunção têm as funções 1–7. */
    for (int bus = 0; bus < 256; bus++)
    {
        for (uint8_t slot = 0; slot < 32; slot++)
        {
            if (read_field((uint8_t)bus, slot, 0, PCI_VENDOR_ID, 2) == 0xFFFF)
            {
                continue;
            }
            bool multi = read_field((uint8_t)bus, slot, 0, PCI_HEADER_TYPE, 1) & 0x80;
            for (uint8_t func = 0; func < (multi ? 8 : 1); func++)
            {
                if (read_field((uint8_t)bus, slot, func, PCI_VENDOR_ID, 2) != 0xFFFF)
                {
                    add_function((uint8_t)bus, slot, func);
                }
            }
        }
    }
    return device_count;
}

int pci_count(void)
{
    return device_count;
}

const struct pci_device* pci_get(int index)
{
    return index >= 0 && index < device_count ? &devices[index] : NULL;
}

const struct pci_device* pci_find(uint16_t vendor, uint16_t device)
{
    for (int i = 0; i < device_count; i++)
    {
        if (devices[i].vendor == vendor && devices[i].device == device)
        {
            return &devices[i];
        }
    }
    return NULL;
}

void pci_enable(const struct pci_device* dev)
{
    uint32_t command = pci_read32(dev->bus, dev->slot, dev->func, PCI_COMMAND);
    command |= PCI_COMMAND_MEMORY | PCI_COMMAND_BUS_MASTER;
    pci_write32(dev->bus, dev->slot, dev->func, PCI_COMMAND, command);
}

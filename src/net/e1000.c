/*
 * Driver do e1000.
 *
 * A placa e a CPU conversam por dois ANÉIS de descritores na RAM:
 *
 *   recepção  a CPU deixa N buffers vazios; a placa grava cada quadro que
 *             chega num deles (DMA), marca o descritor como pronto (DD) e
 *             gera uma interrupção. A CPU processa e devolve o buffer.
 *   envio     a CPU copia o quadro para um buffer, preenche o descritor e
 *             avança o "rabo" (TDT); a placa lê por DMA e transmite.
 *
 *   RDH/TDH ("cabeça") é a placa que avança; RDT/TDT ("rabo"), a CPU. Os
 *   descritores entre a cabeça e o rabo são da placa; os outros, da CPU.
 *
 * DMA usa endereço FÍSICO. O heap do kernel é mapeado em identidade
 * (virtual = físico), então os ponteiros do kmalloc servem direto.
 */

#include "net/e1000.h"
#include "drivers/pic.h"
#include "idt/idt.h"
#include "kernel.h"
#include "lib/string.h"
#include "memory/heap/kheap.h"
#include "memory/paging/paging.h"
#include "status.h"

#define INTEL_VENDOR 0x8086
static const uint16_t supported[] = {
    0x100E,   /* 82540EM: o padrão do QEMU */
    0x100F,   /* 82545EM */
};

/* Registradores (deslocamentos no MMIO do BAR0) */
#define REG_CTRL   0x0000
#define REG_STATUS 0x0008
#define REG_EERD   0x0014
#define REG_ICR    0x00C0   /* causa da interrupção (ler limpa) */
#define REG_IMS    0x00D0   /* liga interrupções               */
#define REG_IMC    0x00D8   /* desliga interrupções            */
#define REG_RCTL   0x0100
#define REG_TCTL   0x0400
#define REG_TIPG   0x0410
#define REG_RDBAL  0x2800
#define REG_RDBAH  0x2804
#define REG_RDLEN  0x2808
#define REG_RDH    0x2810
#define REG_RDT    0x2818
#define REG_TDBAL  0x3800
#define REG_TDBAH  0x3804
#define REG_TDLEN  0x3808
#define REG_TDH    0x3810
#define REG_TDT    0x3818
#define REG_MTA    0x5200   /* 128 palavras: filtro de multicast */
#define REG_RAL0   0x5400
#define REG_RAH0   0x5404

#define CTRL_SLU   (1u << 6)    /* "set link up"                 */
#define STATUS_LU  (1u << 1)    /* o link está de pé             */
#define CTRL_RST   (1u << 26)   /* reset da placa                */

#define RCTL_EN    (1u << 1)
#define RCTL_BAM   (1u << 15)   /* aceita broadcast              */
#define RCTL_SECRC (1u << 26)   /* tira o CRC do quadro recebido */
/* BSIZE = 00: buffers de 2048 bytes */

#define TCTL_EN    (1u << 1)
#define TCTL_PSP   (1u << 3)    /* completa quadros curtos até 64 bytes */
#define TCTL_CT    (0x0Fu << 4) /* limiar de colisão (o recomendado) */
#define TCTL_COLD  (0x40u << 12)/* distância de colisão, full duplex */

#define INT_TXDW   (1u << 0)
#define INT_LSC    (1u << 2)    /* o cabo (link) mudou */
#define INT_RXDMT0 (1u << 4)
#define INT_RXO    (1u << 6)
#define INT_RXT0   (1u << 7)    /* chegou quadro */

#define DESC_DD    (1u << 0)    /* "descriptor done" */
#define DESC_EOP   (1u << 1)    /* fim do quadro     */
#define TX_CMD_EOP  (1u << 0)
#define TX_CMD_IFCS (1u << 1)   /* a placa calcula e põe o CRC */
#define TX_CMD_RS   (1u << 3)   /* avise (DD) quando enviar    */

#define RX_COUNT 32             /* múltiplo de 8 (o anel tem múltiplo de 128 bytes) */
#define TX_COUNT 8
#define BUF_SIZE 2048
#define MMIO_SIZE (128 * 1024)

struct rx_desc
{
    uint64_t addr;
    uint16_t length;
    uint16_t checksum;
    uint8_t status;
    uint8_t errors;
    uint16_t special;
} __attribute__((packed));

struct tx_desc
{
    uint64_t addr;
    uint16_t length;
    uint8_t cso;
    uint8_t cmd;
    uint8_t status;
    uint8_t css;
    uint16_t special;
} __attribute__((packed));

_Static_assert(sizeof(struct rx_desc) == 16 && sizeof(struct tx_desc) == 16, "descritores de 16 bytes");

static volatile uint8_t* mmio;
static const struct pci_device* pci;
static volatile struct rx_desc* rx_ring;
static volatile struct tx_desc* tx_ring;
static uint8_t* rx_buffers;
static uint8_t* tx_buffers;
static uint32_t rx_next;    /* próximo descritor de recepção a olhar */
static uint32_t tx_next;    /* próximo descritor de envio a usar     */
static uint32_t irq_count;
static struct net_device netdev;

static inline uint32_t reg_read(uint32_t reg)
{
    return *(volatile uint32_t*)(mmio + reg);
}

static inline void reg_write(uint32_t reg, uint32_t value)
{
    *(volatile uint32_t*)(mmio + reg) = value;
}

/* Lê uma palavra da EEPROM (onde fica o MAC numa placa de verdade). */
static bool eeprom_read(uint8_t address, uint16_t* out)
{
    reg_write(REG_EERD, 1u | (uint32_t)address << 8);
    for (int i = 0; i < 100000; i++)
    {
        uint32_t value = reg_read(REG_EERD);
        if (value & (1u << 4))   /* DONE */
        {
            *out = (uint16_t)(value >> 16);
            return true;
        }
    }
    return false;
}

static void read_mac(uint8_t mac[ETH_ALEN])
{
    uint16_t words[3];
    if (eeprom_read(0, &words[0]) && eeprom_read(1, &words[1]) && eeprom_read(2, &words[2]))
    {
        for (int i = 0; i < 3; i++)
        {
            mac[2 * i] = (uint8_t)words[i];
            mac[2 * i + 1] = (uint8_t)(words[i] >> 8);
        }
        return;
    }
    /* Sem EEPROM: o endereço que a placa já carregou nos registradores. */
    uint32_t low = reg_read(REG_RAL0), high = reg_read(REG_RAH0);
    for (int i = 0; i < 4; i++)
    {
        mac[i] = (uint8_t)(low >> (8 * i));
    }
    mac[4] = (uint8_t)high;
    mac[5] = (uint8_t)(high >> 8);
}

static void receive_all(void)
{
    while (rx_ring[rx_next].status & DESC_DD)
    {
        volatile struct rx_desc* d = &rx_ring[rx_next];
        if ((d->status & DESC_EOP) && d->errors == 0)
        {
            net_receive(rx_buffers + rx_next * BUF_SIZE, d->length);
        }
        d->status = 0;
        /* Devolve o descritor à placa: o rabo passa a ser este. */
        reg_write(REG_RDT, rx_next);
        rx_next = (rx_next + 1) % RX_COUNT;
    }
}

static void e1000_irq(struct interrupt_frame* frame)
{
    irq_count++;
    uint32_t cause = reg_read(REG_ICR);   /* ler limpa: a linha da IRQ desce */
    if (cause & INT_LSC)
    {
        /* Depois do reset a placa renegocia o link (no QEMU, ~500 ms). */
        netdev.link_up = (reg_read(REG_STATUS) & STATUS_LU) != 0;
    }
    if (cause & (INT_RXT0 | INT_RXDMT0 | INT_RXO))
    {
        receive_all();
    }
}

static int e1000_send(struct net_device* dev, const void* frame, uint16_t len)
{
    if (len > BUF_SIZE)
    {
        return -EINVARG;
    }
    volatile struct tx_desc* d = &tx_ring[tx_next];
    if (d->cmd && !(d->status & DESC_DD))
    {
        /* O anel deu a volta e a placa ainda não enviou este: espera um pouco. */
        for (int i = 0; i < 1000000 && !(d->status & DESC_DD); i++)
        {
        }
        if (!(d->status & DESC_DD))
        {
            return -EIO;
        }
    }
    uint8_t* buffer = tx_buffers + tx_next * BUF_SIZE;
    memcpy(buffer, frame, len);
    d->addr = (uint32_t)buffer;
    d->length = len;
    d->cmd = TX_CMD_EOP | TX_CMD_IFCS | TX_CMD_RS;
    d->status = 0;
    tx_next = (tx_next + 1) % TX_COUNT;
    __asm__ volatile("" ::: "memory");   /* o descritor antes do rabo */
    reg_write(REG_TDT, tx_next);
    return PEACHOS_ALL_OK;
}

static const struct pci_device* find_card(void)
{
    for (size_t i = 0; i < sizeof(supported) / sizeof(supported[0]); i++)
    {
        const struct pci_device* d = pci_find(INTEL_VENDOR, supported[i]);
        if (d)
        {
            return d;
        }
    }
    return NULL;
}

int e1000_init(void)
{
    pci = find_card();
    if (!pci)
    {
        return -ENODEV;
    }
    if (pci->bar[0] & 1)
    {
        return -ENODEV;   /* BAR0 de porta de E/S: esperávamos memória */
    }
    pci_enable(pci);
    mmio = (volatile uint8_t*)(pci->bar[0] & ~0xFu);

    /* Registradores de dispositivo não podem passar pelo cache da CPU. */
    for (uint32_t off = 0; off < MMIO_SIZE; off += PAGING_PAGE_SIZE)
    {
        void* page = (void*)((uint32_t)mmio + off);
        paging_map(kernel_paging_chunk(), page, page,
                   PAGING_CACHE_DISABLED | PAGING_IS_WRITEABLE | PAGING_IS_PRESENT);
    }

    reg_write(REG_IMC, 0xFFFFFFFFu);   /* nada de interrupção durante o reset */
    reg_write(REG_CTRL, reg_read(REG_CTRL) | CTRL_RST);
    for (int i = 0; i < 100000 && (reg_read(REG_CTRL) & CTRL_RST); i++)
    {
    }
    reg_write(REG_IMC, 0xFFFFFFFFu);
    reg_write(REG_CTRL, reg_read(REG_CTRL) | CTRL_SLU);

    read_mac(netdev.mac);
    for (int i = 0; i < 128; i++)
    {
        reg_write(REG_MTA + 4 * i, 0);
    }

    rx_ring = kzalloc(RX_COUNT * sizeof(struct rx_desc));
    tx_ring = kzalloc(TX_COUNT * sizeof(struct tx_desc));
    rx_buffers = kzalloc(RX_COUNT * BUF_SIZE);
    tx_buffers = kzalloc(TX_COUNT * BUF_SIZE);
    if (!rx_ring || !tx_ring || !rx_buffers || !tx_buffers)
    {
        return -ENOMEM;
    }

    for (int i = 0; i < RX_COUNT; i++)
    {
        rx_ring[i].addr = (uint32_t)(rx_buffers + i * BUF_SIZE);
    }
    reg_write(REG_RDBAL, (uint32_t)rx_ring);
    reg_write(REG_RDBAH, 0);
    reg_write(REG_RDLEN, RX_COUNT * sizeof(struct rx_desc));
    reg_write(REG_RDH, 0);
    reg_write(REG_RDT, RX_COUNT - 1);   /* todos menos um são da placa */
    rx_next = 0;
    reg_write(REG_RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC);

    reg_write(REG_TDBAL, (uint32_t)tx_ring);
    reg_write(REG_TDBAH, 0);
    reg_write(REG_TDLEN, TX_COUNT * sizeof(struct tx_desc));
    reg_write(REG_TDH, 0);
    reg_write(REG_TDT, 0);
    tx_next = 0;
    reg_write(REG_TCTL, TCTL_EN | TCTL_PSP | TCTL_CT | TCTL_COLD);
    reg_write(REG_TIPG, 0x0060200A);   /* intervalos entre quadros: o do manual */

    netdev.name = "e1000";
    netdev.send = e1000_send;
    netdev.link_up = (reg_read(REG_STATUS) & STATUS_LU) != 0;
    net_init(&netdev);

    idt_register_interrupt_callback(PIC_IRQ_BASE + pci->irq, e1000_irq);
    pic_unmask(pci->irq);
    reg_read(REG_ICR);
    reg_write(REG_IMS, INT_RXT0 | INT_RXDMT0 | INT_RXO | INT_LSC);
    return PEACHOS_ALL_OK;
}

const struct pci_device* e1000_pci(void)
{
    return pci;
}

uint32_t e1000_interrupts(void)
{
    return irq_count;
}

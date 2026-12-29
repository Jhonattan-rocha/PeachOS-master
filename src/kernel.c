#include "kernel.h"
#include "config.h"
#include "status.h"
#include "console/console.h"
#include "video/terminal.h"
#include "drivers/pic.h"
#include "drivers/pit.h"
#include "drivers/serial.h"
#include "drivers/power.h"
#include "cpu/fpu.h"
#include "gdt/gdt.h"
#include "idt/idt.h"
#include "memory/heap/kheap.h"
#include "memory/paging/paging.h"
#include "disk/ata.h"
#include "drivers/pci.h"
#include "net/e1000.h"
#include "disk/disk.h"
#include "fs/file.h"
#include "isr80h/isr80h.h"
#include "keyboard/keyboard.h"
#include "task/task.h"
#include "lib/printf.h"
#include <stdarg.h>

static struct paging_4gb_chunk* kernel_chunk = NULL;

struct paging_4gb_chunk* kernel_paging_chunk(void)
{
    return kernel_chunk;
}

void kernel_page(void)
{
    kernel_registers();
    paging_switch(kernel_chunk);
}

void panic(const char* fmt, ...)
{
    __asm__ volatile("cli");

    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    kprintf_color(VGA_COLOR(VGA_WHITE, VGA_RED), "\n*** KERNEL PANIC: %s ***\n", msg);
    kprintf("O sistema foi parado.\n");

    /* Nos testes (QEMU com isa-debug-exit) isso encerra a VM com falha. */
    power_qemu_exit(1);
    for (;;)
    {
        __asm__ volatile("cli; hlt");
    }
}

static void boot_step(const char* what)
{
    kprintf_color(VGA_COLOR(VGA_LIGHT_GREEN, VGA_BLACK), "  [ok] ");
    kprintf("%s\n", what);
}

/* "[ok] disco 1: FAT16 "DADOS", 16 MiB (primario, escravo)" */
static void boot_disk(const struct disk* disk)
{
    uint32_t mib = disk->sectors / (1024 * 1024 / PEACHOS_SECTOR_SIZE);
    const char* where = disk->ata ? ata_position_name(disk->ata->position) : "?";
    if (disk->filesystem)
    {
        kprintf_color(VGA_COLOR(VGA_LIGHT_GREEN, VGA_BLACK), "  [ok] ");
        kprintf("disco %d: %s", disk->id, disk->filesystem->name);
        if (disk->label[0])
        {
            kprintf(" \"%s\"", disk->label);
        }
        kprintf(", %u MiB (%s)\n", (unsigned)mib, where);
    }
    else
    {
        kprintf_color(VGA_COLOR(VGA_YELLOW, VGA_BLACK), "  [aviso] ");
        kprintf("disco %d: %u MiB (%s), sem sistema de arquivos reconhecido\n", disk->id,
                (unsigned)mib, where);
    }
}

#define NET_BOOT_WAIT_MS 3000

/* Dorme (sti; hlt) até @p done ou o prazo; as IRQs da placa e do timer
 * fazem a pilha de rede andar enquanto isso. */
static bool wait_until(bool (*done)(void), uint32_t timeout_ms)
{
    uint32_t deadline = pit_uptime_ms() + timeout_ms;
    while (!done() && (int32_t)(pit_uptime_ms() - deadline) < 0)
    {
        __asm__ volatile("sti\n\thlt\n\tcli" ::: "memory");
    }
    return done();
}

static bool net_configured(void)
{
    return net_config()->configured;
}

static bool gateway_known(void)
{
    uint8_t mac[ETH_ALEN];
    return arp_lookup(net_config()->gateway, mac);
}

/* PCI, a placa de rede e o DHCP. Sem placa ou sem DHCP, o boot segue. */
static void boot_network(void)
{
    kprintf_color(VGA_COLOR(VGA_LIGHT_GREEN, VGA_BLACK), "  [ok] ");
    kprintf("PCI: %d dispositivo(s)\n", pci_init());

    if (e1000_init() < 0)
    {
        kprintf_color(VGA_COLOR(VGA_YELLOW, VGA_BLACK), "  [aviso] ");
        kprintf("rede: nenhuma placa e1000\n");
        return;
    }
    const struct pci_device* card = e1000_pci();
    char mac[18];
    net_format_mac(net_device()->mac, mac);
    kprintf_color(VGA_COLOR(VGA_LIGHT_GREEN, VGA_BLACK), "  [ok] ");
    kprintf("rede: e1000 %s (PCI %02x:%02x.%u, IRQ %u)\n", mac, card->bus, card->slot, card->func,
            card->irq);

    if (!wait_until(net_configured, NET_BOOT_WAIT_MS))
    {
        kprintf_color(VGA_COLOR(VGA_YELLOW, VGA_BLACK), "  [aviso] ");
        kprintf("rede: nenhum servidor DHCP respondeu; continuo tentando\n");
        net_announce_when_configured(true);
        return;
    }
    const struct net_config* c = net_config();
    char ip[16], gateway[16], dns[16], gateway_mac[18];
    const char* gateway_where = "sem resposta ao ARP";
    net_format_ip(c->ip, ip);
    net_format_ip(c->gateway, gateway);
    net_format_ip(c->dns, dns);
    if (c->gateway)
    {
        arp_request(c->gateway);
        uint8_t m[ETH_ALEN];
        if (wait_until(gateway_known, 1000) && arp_lookup(c->gateway, m))
        {
            net_format_mac(m, gateway_mac);
            gateway_where = gateway_mac;
        }
    }
    kprintf_color(VGA_COLOR(VGA_LIGHT_GREEN, VGA_BLACK), "  [ok] ");
    kprintf("rede: %s/%d, gateway %s (%s), DNS %s (DHCP)\n", ip, net_prefix_length(c->netmask), gateway,
            gateway_where, dns);
}

void kernel_main(void)
{
    /* GDT e TSS primeiro: tudo depois depende dos seletores certos. */
    gdt_init();
    console_init();
    kheap_init();

    pic_init();
    idt_init();
    serial_init();

    kprintf_color(VGA_COLOR(VGA_LIGHT_MAGENTA, VGA_BLACK), "PeachOS %s\n", PEACHOS_VERSION);
    boot_step("GDT, TSS, IDT e PIC");
    switch (fpu_init())
    {
    case FPU_SSE:
        boot_step("FPU e SSE (estado proprio por processo)");
        break;
    case FPU_X87:
        boot_step("FPU x87, sem SSE (estado proprio por processo)");
        break;
    case FPU_NONE:
        kprintf_color(VGA_COLOR(VGA_YELLOW, VGA_BLACK), "  [aviso] ");
        kprintf("CPU sem FXSAVE: ponto flutuante desligado\n");
        break;
    }
    kprintf_color(VGA_COLOR(VGA_LIGHT_GREEN, VGA_BLACK), "  [ok] ");
    kprintf("heap do kernel: %u MiB\n", (unsigned)(kheap_total_bytes() / (1024 * 1024)));

    pit_init(PEACHOS_TIMER_HZ);
    pic_unmask(IRQ_TIMER);
    boot_step("timer (PIT) a 100 Hz");

    fs_init();
    disk_search_and_init();
    struct disk* disk0 = disk_get(0);
    if (!disk0 || !disk0->filesystem)
    {
        panic("nenhum sistema de arquivos reconhecido no disco 0");
    }
    for (int i = 0; i < disk_count(); i++)
    {
        boot_disk(disk_get(i));
    }

    /* Diretório do kernel: identidade nos 4 GiB, acesso só para o ring 0. */
    kernel_chunk = paging_new_4gb(PAGING_IS_WRITEABLE | PAGING_IS_PRESENT);
    if (!kernel_chunk)
    {
        panic("sem memoria para as tabelas de paginas do kernel");
    }
    paging_switch(kernel_chunk);
    enable_paging();
    boot_step("paginacao");

    isr80h_register_commands();
    boot_network();
    keyboard_init();
    boot_step(serial_present() ? "teclado e serial (COM1)" : "teclado");

    kprintf("\n");
    task_run_next();
}

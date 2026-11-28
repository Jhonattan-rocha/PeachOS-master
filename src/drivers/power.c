#include "drivers/power.h"
#include "io/io.h"

static void halt_forever(void) __attribute__((noreturn));
static void halt_forever(void)
{
    for (;;)
    {
        __asm__ volatile("cli; hlt");
    }
}

void power_qemu_exit(unsigned char code)
{
    outb(0xF4, code);
}

void power_off(void)
{
    outw(0x604, 0x2000);    /* QEMU (PIIX4/ICH9, versões atuais) */
    outw(0xB004, 0x2000);   /* Bochs e QEMU antigos             */
    outw(0x4004, 0x3400);   /* VirtualBox                       */
    halt_forever();
}

void power_reboot(void)
{
    /* Espera o buffer de entrada do 8042 esvaziar e manda o pulso de reset. */
    for (int i = 0; i < 100000 && (insb(0x64) & 0x02); i++)
    {
    }
    outb(0x64, 0xFE);

    /* Plano B: triple fault (IDT vazia + interrupção). */
    struct __attribute__((packed)) { uint16_t limit; uint32_t base; } null_idt = { 0, 0 };
    __asm__ volatile("lidt %0; int $3" : : "m"(null_idt));
    halt_forever();
}

#include "idt/idt.h"
#include "config.h"
#include "kernel.h"
#include "status.h"
#include "console/console.h"
#include "drivers/pic.h"
#include "drivers/pit.h"
#include "isr80h/isr80h.h"
#include "net/net.h"
#include "task/task.h"
#include "task/process.h"
#include "lib/string.h"

struct idt_desc
{
    uint16_t offset_1;   /* bits 0–15 do endereço do tratador */
    uint16_t selector;   /* seletor de código (kernel)        */
    uint8_t zero;
    uint8_t type_attr;   /* presente, DPL, tipo do gate       */
    uint16_t offset_2;   /* bits 16–31 do endereço            */
} __attribute__((packed));

struct idtr_desc
{
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

/* 0x8E = presente, DPL 0, interrupt gate 32 bits (desliga IF ao entrar).
 * 0xEE = o mesmo com DPL 3: só a syscall pode ser chamada com `int` do ring 3.
 * O original usava 0xEE em tudo; um programa podia "forjar" exceções. */
#define IDT_GATE_KERNEL 0x8E
#define IDT_GATE_USER   0xEE

static struct idt_desc idt_descriptors[PEACHOS_TOTAL_INTERRUPTS];
static struct idtr_desc idtr_descriptor;
static INTERRUPT_CALLBACK_FUNCTION interrupt_callbacks[PEACHOS_TOTAL_INTERRUPTS];

extern void* interrupt_pointer_table[PEACHOS_TOTAL_INTERRUPTS];
extern void idt_load(struct idtr_desc* ptr);

static const char* const exception_names[32] = {
    "Divisao por zero", "Debug", "NMI", "Breakpoint", "Overflow",
    "Fora dos limites (BOUND)", "Instrucao invalida", "Coprocessador ausente",
    "Double fault", "Coprocessor segment overrun", "TSS invalida",
    "Segmento ausente", "Falha na pilha", "Protecao geral (GPF)", "Page fault",
    "Reservada", "Erro de ponto flutuante", "Alignment check", "Machine check",
    "Excecao SIMD", "Virtualizacao", "Control protection", "Reservada",
    "Reservada", "Reservada", "Reservada", "Reservada", "Reservada",
    "Hypervisor injection", "VMM communication", "Security exception", "Reservada",
};

static void idt_set(int interrupt_no, void* address, uint8_t type_attr)
{
    struct idt_desc* desc = &idt_descriptors[interrupt_no];
    desc->offset_1 = (uint32_t)address & 0x0000FFFF;
    desc->selector = KERNEL_CODE_SELECTOR;
    desc->zero = 0x00;
    desc->type_attr = type_attr;
    desc->offset_2 = (uint32_t)address >> 16;
}

static uint32_t read_cr2(void)
{
    uint32_t value;
    __asm__ volatile("mov %%cr2, %0" : "=r"(value));
    return value;
}

static void dump_frame(const struct interrupt_frame* f)
{
    kprintf("  EAX=%08x EBX=%08x ECX=%08x EDX=%08x\n",
            (unsigned)f->eax, (unsigned)f->ebx, (unsigned)f->ecx, (unsigned)f->edx);
    kprintf("  ESI=%08x EDI=%08x EBP=%08x\n", (unsigned)f->esi, (unsigned)f->edi, (unsigned)f->ebp);
    kprintf("  EIP=%04x:%08x EFLAGS=%08x ERR=%08x\n",
            (unsigned)f->cs, (unsigned)f->ip, (unsigned)f->flags, (unsigned)f->error_code);
}

/*
 * Exceção da CPU. Se veio de um programa, só ele morre (com uma mensagem
 * explicando o motivo). Se veio do kernel, é um bug do kernel: panic.
 * O original matava o processo atual em ambos os casos, em silêncio (I05).
 */
static void handle_exception(struct interrupt_frame* frame)
{
    const char* name = exception_names[frame->int_no];

    if (!interrupt_from_user(frame))
    {
        kprintf_color(0x4F, "\n*** EXCECAO NO KERNEL: %s (#%u) ***\n", name, (unsigned)frame->int_no);
        dump_frame(frame);
        if (frame->int_no == 14)
        {
            kprintf("  endereco acessado (CR2) = %08x\n", (unsigned)read_cr2());
        }
        panic("excecao %u no kernel", (unsigned)frame->int_no);
    }

    struct process* process = task_current()->process;
    kprintf_color(0x0C, "\n[kernel] processo '%s' (pid %d) encerrado: %s em EIP=%08x",
                  process->filename, process->id, name, (unsigned)frame->ip);
    if (frame->int_no == 14)
    {
        kprintf_color(0x0C, " (endereco %08x)", (unsigned)read_cr2());
    }
    print("\n");

    process_exit(process, (int)(128 + frame->int_no));
    task_run_next();
}

static void idt_clock(struct interrupt_frame* frame)
{
    pit_tick();
    task_wake_sleepers();
    net_tick(pit_uptime_ms());   /* retransmissões do DHCP, ARPs pendentes */

    /* Preempção: só trocamos de tarefa se um programa foi interrompido.
     * Se o kernel estava ocioso (hlt), o laço de espera cuida disso. */
    if (interrupt_from_user(frame))
    {
        pic_send_eoi(IRQ_TIMER);
        task_run_next();
    }
}

void interrupt_handler(struct interrupt_frame* frame)
{
    uint32_t vector = frame->int_no;
    bool from_user = interrupt_from_user(frame);

    kernel_page();
    if (from_user)
    {
        task_current_save_state(frame);
    }

    if (vector == PEACHOS_SYSCALL_VECTOR)
    {
        frame->eax = (uint32_t)isr80h_handle_command((int)frame->eax, frame);
    }
    else if (vector < 32)
    {
        handle_exception(frame);
    }
    else if (interrupt_callbacks[vector])
    {
        interrupt_callbacks[vector](frame);
    }

    if (pic_is_irq_vector((int)vector))
    {
        pic_send_eoi((uint8_t)(vector - PIC_IRQ_BASE));
    }

    if (from_user)
    {
        /* O processo pode ter sido morto (Ctrl+C) ou bloqueado durante o
         * tratamento; nesse caso ele não pode voltar a rodar agora. */
        if (!task_is_runnable(task_current()))
        {
            task_run_next();
        }
        task_page();
    }
}

void idt_init(void)
{
    memset(idt_descriptors, 0, sizeof(idt_descriptors));
    idtr_descriptor.limit = sizeof(idt_descriptors) - 1;
    idtr_descriptor.base = (uint32_t)idt_descriptors;

    for (int i = 0; i < PEACHOS_TOTAL_INTERRUPTS; i++)
    {
        idt_set(i, interrupt_pointer_table[i], IDT_GATE_KERNEL);
    }
    idt_set(PEACHOS_SYSCALL_VECTOR, interrupt_pointer_table[PEACHOS_SYSCALL_VECTOR], IDT_GATE_USER);

    idt_register_interrupt_callback(PIC_IRQ_BASE + IRQ_TIMER, idt_clock);
    idt_load(&idtr_descriptor);
}

int idt_register_interrupt_callback(int interrupt, INTERRUPT_CALLBACK_FUNCTION callback)
{
    if (interrupt < 0 || interrupt >= PEACHOS_TOTAL_INTERRUPTS)
    {
        return -EINVARG;
    }

    interrupt_callbacks[interrupt] = callback;
    return PEACHOS_ALL_OK;
}

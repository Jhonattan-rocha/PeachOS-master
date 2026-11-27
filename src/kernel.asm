; =============================================================================
; PeachOS — ponto de entrada do kernel
; -----------------------------------------------------------------------------
; O bootloader salta para cá (endereço 0x00100000) já em modo protegido,
; com segmentos planos e interrupções desligadas. Antes de entrar no C:
;
;   1. recarregamos os segmentos de dados com o seletor do kernel;
;   2. zeramos o .bss — o C assume que variáveis globais sem inicializador
;      começam em zero, e nada garante isso na RAM (bug B04);
;   3. apontamos ESP para uma pilha reservada no .bss do próprio kernel.
;
; A seção .text.entry é posta em primeiro lugar pelo linker script, então
; _start fica exatamente no endereço de carga, qualquer que seja a ordem
; dos objetos na linha de link.
; =============================================================================

[BITS 32]

global _start
global kernel_registers
extern kernel_main
extern __bss_start
extern __bss_end

KERNEL_DATA_SELECTOR equ 0x10
BOOT_STACK_SIZE      equ 16384

section .text.entry progbits alloc exec nowrite align=16

_start:
    mov ax, KERNEL_DATA_SELECTOR
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    cld
    mov edi, __bss_start
    mov ecx, __bss_end
    sub ecx, edi
    xor eax, eax
    rep stosb

    mov esp, boot_stack_top
    xor ebp, ebp                    ; marca o fim da cadeia de frames (GDB/backtrace)

    call kernel_main

    ; kernel_main nunca deveria retornar; se retornar, paramos a CPU.
.hang:
    cli
    hlt
    jmp .hang

section .text

; void kernel_registers(void)
; Recarrega os seletores de dados do kernel. Usado ao entrar no kernel vindo
; de um processo de usuário (que estava com os seletores de ring 3).
kernel_registers:
    mov ax, KERNEL_DATA_SELECTOR
    mov ds, ax
    mov es, ax
    mov gs, ax
    mov fs, ax
    ret

section .bss
align 16
boot_stack_bottom:
    resb BOOT_STACK_SIZE
boot_stack_top:

; void gdt_load(struct gdt* gdt, int size)
; Carrega a GDT e recarrega TODOS os seletores. Os registradores de segmento
; guardam uma cópia do descritor; sem recarregar, continuariam usando a GDT
; antiga do bootloader.

[BITS 32]
section .text
global gdt_load

KERNEL_CODE_SELECTOR equ 0x08
KERNEL_DATA_SELECTOR equ 0x10

gdt_load:
    mov eax, [esp+4]
    mov [gdt_descriptor + 2], eax
    mov ax, [esp+8]
    mov [gdt_descriptor], ax
    lgdt [gdt_descriptor]

    mov ax, KERNEL_DATA_SELECTOR
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    jmp KERNEL_CODE_SELECTOR:.reload_cs
.reload_cs:
    ret

section .data
gdt_descriptor:
    dw 0x00 ; tamanho - 1
    dd 0x00 ; endereço

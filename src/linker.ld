/*
 * PeachOS — linker script do kernel
 *
 * Gera um ELF (build/kernel.elf, com símbolos para o GDB). O binário puro
 * gravado no disco (build/kernel.bin) sai dele via `objcopy -O binary`.
 *
 * Layout (endereços físicos = virtuais; o kernel roda em identidade):
 *
 *   0x00100000  .text   (.text.entry primeiro: _start fica no endereço de carga)
 *               .asm    (rotinas em assembly do curso)
 *               .rodata
 *               .data
 *               .bss    (zerado por kernel.asm; não ocupa espaço no .bin)
 *   __kernel_end
 *
 * O ASSERT no fim garante que o kernel nunca cresça até a região virtual
 * que os processos de usuário usam (pilha em 0x003FB000, código em 0x00400000).
 */

ENTRY(_start)
OUTPUT_FORMAT(elf32-i386)
OUTPUT_ARCH(i386)

KERNEL_LOAD_ADDR = 0x00100000;
USER_REGION_START = 0x003F0000;

SECTIONS
{
    . = KERNEL_LOAD_ADDR;
    __kernel_start = .;

    .text : ALIGN(4096)
    {
        KEEP(*(.text.entry))
        *(.text .text.*)
    }

    .asm : ALIGN(4096)
    {
        *(.asm)
    }

    .rodata : ALIGN(4096)
    {
        *(.rodata .rodata.*)
    }

    .data : ALIGN(4096)
    {
        *(.data .data.*)
    }

    .bss : ALIGN(4096)
    {
        __bss_start = .;
        *(COMMON)
        *(.bss .bss.*)
        . = ALIGN(16);
        __bss_end = .;
    }

    . = ALIGN(4096);
    __kernel_end = .;

    /DISCARD/ :
    {
        *(.comment)
        *(.eh_frame*)
        *(.note*)
    }
}

ASSERT(__kernel_end <= USER_REGION_START,
       "kernel grande demais: invadiria a regiao virtual dos processos")

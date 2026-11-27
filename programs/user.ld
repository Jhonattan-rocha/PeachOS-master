/*
 * PeachOS — linker script dos programas de usuário
 *
 * Todo programa é um ELF32 executável ligado no endereço virtual 0x00400000
 * (PEACHOS_PROGRAM_VIRTUAL_ADDRESS em src/config.h). Cada seção começa numa
 * página nova para que o kernel possa mapear código (somente leitura) e
 * dados (leitura/escrita) com permissões diferentes.
 */
ENTRY(_start)
OUTPUT_FORMAT(elf32-i386)
OUTPUT_ARCH(i386)

SECTIONS
{
    . = 0x00400000;

    .text : ALIGN(4096)
    {
        KEEP(*(.text.entry))
        *(.text .text.*)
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
        *(COMMON)
        *(.bss .bss.*)
    }

    /DISCARD/ :
    {
        *(.comment)
        *(.eh_frame*)
        *(.note*)
    }
}

#ifndef PEACHOS_CONFIG_H
#define PEACHOS_CONFIG_H

/**
 * @file config.h
 * @brief Constantes de configuração do kernel.
 *
 * Mapa da memória física (o kernel roda com paginação em identidade:
 * endereço virtual = endereço físico):
 *
 *   0x00000000 – 0x000004FF   IVT e BDA da BIOS (não usados)
 *   0x00007C00 – 0x00007DFF   bootloader
 *   0x00007E00 – 0x0000E1FF   tabela do heap do kernel (1 byte por bloco)
 *   0x000B8000 – 0x000BFFFF   memória de vídeo (modo texto)
 *   0x00100000 – __kernel_end imagem do kernel (.text/.rodata/.data/.bss)
 *   0x01000000 – 0x073FFFFF   heap do kernel (100 MiB, blocos de 4 KiB)
 *
 * Espaço virtual de um processo (diretório de páginas próprio):
 *
 *   0x003F0000 – 0x003FFFFF   pilha do usuário (64 KiB, cresce para baixo)
 *   0x00400000 – ...          segmentos do programa (ELF)
 *   0x40000000 – +32 MiB      heap do usuário (cresce com SYS_SBRK)
 *   demais endereços          identidade, acessíveis só ao kernel, exceto as
 *                             páginas de SYS_MALLOC (API antiga do curso)
 */

/* Seletores da GDT (índice * 8 | RPL) */
#define KERNEL_CODE_SELECTOR    0x08
#define KERNEL_DATA_SELECTOR    0x10
#define USER_CODE_SEGMENT       0x1B   /* índice 3, RPL 3 */
#define USER_DATA_SEGMENT       0x23   /* índice 4, RPL 3 */
#define TSS_SELECTOR            0x28   /* índice 5        */
#define PEACHOS_TOTAL_GDT_SEGMENTS 6

/* A arquitetura x86 tem exatamente 256 vetores de interrupção. */
#define PEACHOS_TOTAL_INTERRUPTS 256
#define PEACHOS_SYSCALL_VECTOR   0x80

/* Heap do kernel */
#define PEACHOS_HEAP_SIZE_BYTES    (100 * 1024 * 1024)
#define PEACHOS_HEAP_BLOCK_SIZE    4096
#define PEACHOS_HEAP_ADDRESS       0x01000000
#define PEACHOS_HEAP_TABLE_ADDRESS 0x00007E00

/* Pilha usada pela CPU ao entrar no kernel vindo do ring 3 (TSS.esp0) */
#define PEACHOS_KERNEL_STACK_SIZE  16384

/* Disco e sistema de arquivos */
#define PEACHOS_SECTOR_SIZE          512
#define PEACHOS_DISK_CACHE_SECTORS   128
#define PEACHOS_MAX_DISKS            4      /* 2 canais IDE × mestre/escravo */
#define PEACHOS_MAX_FILESYSTEMS      4
#define PEACHOS_MAX_FILE_DESCRIPTORS 128

/* Processos */
#define PEACHOS_MAX_PROCESSES            16
#define PEACHOS_MAX_PROCESS_FILES        16
#define PEACHOS_MAX_PROGRAM_ALLOCATIONS  256
#define PEACHOS_MAX_PROGRAM_SEGMENTS     8
#define PEACHOS_KEYBOARD_BUFFER_SIZE     256

/* Heap de usuário: região virtual própria de cada processo, que cresce com
 * SYS_SBRK. Fica longe do programa (0x00400000) e do heap do kernel, que é
 * mapeado em identidade (0x01000000–0x073FFFFF). */
#define PEACHOS_USER_HEAP_START  0x40000000
#define PEACHOS_USER_HEAP_MAX    (32 * 1024 * 1024)

#define PEACHOS_PROGRAM_VIRTUAL_ADDRESS          0x00400000
#define PEACHOS_USER_PROGRAM_STACK_SIZE          (64 * 1024)
#define PEACHOS_PROGRAM_VIRTUAL_STACK_ADDRESS_START PEACHOS_PROGRAM_VIRTUAL_ADDRESS
#define PEACHOS_PROGRAM_VIRTUAL_STACK_ADDRESS_END \
    (PEACHOS_PROGRAM_VIRTUAL_STACK_ADDRESS_START - PEACHOS_USER_PROGRAM_STACK_SIZE)

/* Relógio */
#define PEACHOS_TIMER_HZ 100

/* Primeiro programa executado; recriado se todos os processos terminarem. */
#define PEACHOS_INIT_PROGRAM "0:/BIN/shell.elf"

#define PEACHOS_VERSION "2.0.0"

#endif

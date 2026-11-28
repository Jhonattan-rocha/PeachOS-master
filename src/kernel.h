#ifndef PEACHOS_KERNEL_H
#define PEACHOS_KERNEL_H

#include <stdint.h>

/**
 * @file kernel.h
 * @brief Funções centrais do kernel e macros de erro.
 */

/** Ponto de entrada em C, chamado por kernel.asm. Não retorna. */
void kernel_main(void) __attribute__((noreturn));

/**
 * Para o sistema com uma mensagem formatada (estilo printf). Mostra a
 * mensagem na tela e na serial e encerra o QEMU com código de falha quando
 * o dispositivo isa-debug-exit estiver presente (usado pelos testes).
 */
void panic(const char* fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));

/** Troca para o diretório de páginas e os seletores de dados do kernel. */
void kernel_page(void);

/** Recarrega DS/ES/FS/GS com o seletor de dados do kernel (kernel.asm). */
void kernel_registers(void);

/** Diretório de páginas do kernel (identidade, acesso só em ring 0). */
struct paging_4gb_chunk* kernel_paging_chunk(void);

/*
 * Funções que devolvem ponteiro usam o próprio ponteiro para levar um código
 * de erro: ERROR(-ENOMEM) vira o "endereço" 0xFFFFFFFD. Endereços válidos do
 * kernel ficam abaixo de 2 GiB, então nunca são negativos como int.
 */
#define ERROR(value)   ((void*)(intptr_t)(value))
#define ERROR_I(value) ((int)(intptr_t)(value))
#define ISERR(value)   ((int)(intptr_t)(value) < 0)

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define ALIGN_UP(x, a)   (((x) + (a) - 1) & ~((a) - 1))
#define ALIGN_DOWN(x, a) ((x) & ~((a) - 1))

#endif

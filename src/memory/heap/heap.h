#ifndef PEACHOS_HEAP_H
#define PEACHOS_HEAP_H

/**
 * @file heap.h
 * @brief Alocador de blocos de tamanho fixo (4 KiB).
 *
 * O heap é uma região contínua dividida em blocos. Uma tabela à parte tem
 * 1 byte por bloco:
 *
 *   bit 0 (TAKEN)    bloco em uso
 *   bit 6 (IS_FIRST) primeiro bloco de uma alocação
 *   bit 7 (HAS_NEXT) a alocação continua no próximo bloco
 *
 * Toda alocação ocupa um número inteiro de blocos: malloc(1) gasta 4 KiB.
 * É simples e rápido de entender; o preço é o desperdício em alocações
 * pequenas.
 */

#include <stdint.h>
#include <stddef.h>
#include "config.h"

#define HEAP_BLOCK_TABLE_ENTRY_TAKEN 0x01
#define HEAP_BLOCK_TABLE_ENTRY_FREE  0x00
#define HEAP_BLOCK_HAS_NEXT          0x80
#define HEAP_BLOCK_IS_FIRST          0x40

typedef unsigned char HEAP_BLOCK_TABLE_ENTRY;

struct heap_table
{
    HEAP_BLOCK_TABLE_ENTRY* entries;
    size_t total;
};

struct heap
{
    struct heap_table* table;
    void* saddr;          /**< início da área de dados */
    size_t used_blocks;   /**< blocos em uso (estatística) */
};

/** Erros detectados por heap_free (devolvidos negativos). */
enum heap_free_error
{
    HEAP_FREE_OK = 0,
    HEAP_FREE_OUT_OF_RANGE = 1,   /**< ponteiro fora do heap            */
    HEAP_FREE_MISALIGNED = 2,     /**< não é início de bloco            */
    HEAP_FREE_NOT_ALLOCATED = 3,  /**< bloco livre: double free?        */
    HEAP_FREE_NOT_FIRST = 4,      /**< ponteiro do meio de uma alocação */
};

/** Inicializa o heap em [ptr, end). Ambos alinhados ao tamanho do bloco. */
int heap_create(struct heap* heap, void* ptr, void* end, struct heap_table* table);

/** Aloca @p size bytes (arredondado para blocos). NULL se size == 0 ou sem memória. */
void* heap_malloc(struct heap* heap, size_t size);

/**
 * Libera uma alocação. NULL é aceito e ignorado. Qualquer outro ponteiro
 * que não seja o início de uma alocação viva é recusado.
 * @return 0 ou -enum heap_free_error
 */
int heap_free(struct heap* heap, void* ptr);

/** Tamanho em bytes (múltiplo do bloco) da alocação que começa em @p ptr, ou 0. */
size_t heap_allocation_size(struct heap* heap, void* ptr);

#endif

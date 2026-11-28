#ifndef PEACHOS_KHEAP_H
#define PEACHOS_KHEAP_H

/**
 * @file kheap.h
 * @brief Heap do kernel (100 MiB a partir de 0x01000000).
 */

#include <stdint.h>
#include <stddef.h>

void kheap_init(void);
void* kmalloc(size_t size);

/** kmalloc + zera a memória. */
void* kzalloc(size_t size);

/** Libera. kfree(NULL) não faz nada; ponteiro inválido causa panic. */
void kfree(void* ptr);

/** Bytes em uso e total do heap do kernel. */
size_t kheap_used_bytes(void);
size_t kheap_total_bytes(void);

/** Bytes reservados para a alocação que começa em @p ptr (múltiplo de 4 KiB). */
size_t kheap_allocation_size(void* ptr);

#endif

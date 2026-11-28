#ifndef PEACHOS_PAGING_H
#define PEACHOS_PAGING_H

/**
 * @file paging.h
 * @brief Paginação x86 de 32 bits (páginas de 4 KiB, dois níveis).
 *
 * Um endereço virtual se divide em:
 *
 *   31        22 21        12 11          0
 *   [ diretório ][  tabela   ][ deslocamento]
 *
 * O diretório (1024 entradas) aponta para tabelas (1024 entradas cada), que
 * apontam para páginas físicas de 4 KiB. Cada entrada tem flags: presente,
 * escrita permitida e acesso pelo usuário (ring 3). Para o ring 3 acessar
 * uma página, a flag de usuário precisa estar na entrada do diretório E na
 * da tabela.
 *
 * Tabelas compartilhadas: o kernel mapeia os 4 GiB em identidade, só para
 * supervisor. Um processo novo não copia isso: o diretório dele aponta para
 * as MESMAS tabelas do kernel. Só quando o processo mapeia algo numa faixa
 * de 4 MiB é que aquela tabela é copiada ("copy-on-write" de tabelas). Isso
 * reduz o custo de cada processo de 4 MiB (código original) para alguns KiB.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define PAGING_CACHE_DISABLED  0b00010000
#define PAGING_WRITE_THROUGH   0b00001000
#define PAGING_ACCESS_FROM_ALL 0b00000100
#define PAGING_IS_WRITEABLE    0b00000010
#define PAGING_IS_PRESENT      0b00000001

#define PAGING_TOTAL_ENTRIES_PER_TABLE 1024
#define PAGING_PAGE_SIZE 4096

struct paging_4gb_chunk
{
    uint32_t* directory_entry;
    /** bit i ligado = a tabela i pertence a este diretório (deve ser liberada) */
    uint32_t private_tables[PAGING_TOTAL_ENTRIES_PER_TABLE / 32];
};

/** Diretório completo em identidade (usado pelo kernel). */
struct paging_4gb_chunk* paging_new_4gb(uint8_t flags);

/** Diretório de processo que compartilha as tabelas de @p kernel. */
struct paging_4gb_chunk* paging_new_shared(struct paging_4gb_chunk* kernel);

void paging_free_4gb(struct paging_4gb_chunk* chunk);
void paging_switch(struct paging_4gb_chunk* directory);
void enable_paging(void);

uint32_t* paging_4gb_chunk_get_directory(struct paging_4gb_chunk* chunk);
bool paging_is_aligned(void* addr);

/** Mapeia uma página virtual para uma física com @p flags. Ambas alinhadas. */
int paging_map(struct paging_4gb_chunk* directory, void* virt, void* phys, int flags);
int paging_map_range(struct paging_4gb_chunk* directory, void* virt, void* phys, int count, int flags);
int paging_map_to(struct paging_4gb_chunk* directory, void* virt, void* phys, void* phys_end, int flags);

/** Escreve a entrada da tabela correspondente a @p virt (copia a tabela se compartilhada). */
int paging_set(struct paging_4gb_chunk* directory, void* virt, uint32_t val);

/** Lê a entrada da tabela correspondente a @p virt. */
uint32_t paging_get(uint32_t* directory, void* virt);

void* paging_align_address(void* ptr);
void* paging_align_to_lower_page(void* addr);
void* paging_get_physical_address(uint32_t* directory, void* virt);

#endif

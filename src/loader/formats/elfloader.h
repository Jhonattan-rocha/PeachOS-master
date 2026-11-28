#ifndef PEACHOS_ELFLOADER_H
#define PEACHOS_ELFLOADER_H

/**
 * @file elfloader.h
 * @brief Carregador de executáveis ELF32.
 *
 * Um ELF executável descreve, nos "program headers", quais pedaços do
 * arquivo vão para quais endereços virtuais (segmentos PT_LOAD). Cada
 * segmento tem p_filesz bytes no arquivo e ocupa p_memsz bytes na memória;
 * a diferença (o .bss) deve começar zerada.
 */

#include <stdint.h>
#include <stddef.h>
#include "loader/formats/elf.h"
#include "config.h"
#include "peachos/types.h"

/** Um segmento já carregado em memória do kernel, pronto para mapear. */
struct elf_segment
{
    void* phys;           /**< memória (alinhada em página) com o conteúdo */
    uint32_t vaddr;       /**< endereço virtual da primeira página         */
    uint32_t size;        /**< bytes, múltiplo de 4096                     */
    uint32_t flags;       /**< PF_R / PF_W / PF_X                          */
};

struct elf_file
{
    char filename[PEACHOS_MAX_PATH];
    uint32_t entry;
    int segment_count;
    struct elf_segment segments[PEACHOS_MAX_PROGRAM_SEGMENTS];
};

/**
 * Valida um ELF que está inteiro na memória: cabeçalho, arquitetura e se
 * TODOS os offsets/tamanhos ficam dentro do arquivo e os segmentos dentro
 * da faixa de usuário, sem se sobrepor. Função pura (testável no host).
 * @return 0 ou -EINFORMAT
 */
int elf_validate(const void* data, uint32_t size);

/** Lê, valida e carrega os segmentos de @p filename. */
int elf_load(const char* filename, struct elf_file** file_out);

/** Libera os segmentos e a estrutura. */
void elf_close(struct elf_file* file);

#endif

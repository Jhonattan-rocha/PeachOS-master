#ifndef PEACHOS_FAT16_H
#define PEACHOS_FAT16_H

/**
 * @file fat16.h
 * @brief Driver do sistema de arquivos FAT16 (leitura e escrita).
 *
 * Layout de um volume FAT16 (unidades em setores de 512 bytes):
 *
 *   [ reservados ][ FAT #1 ][ FAT #2 ][ diretório raiz ][ área de dados ... ]
 *     ^ setor 0 = boot sector com o BPB
 *
 * - A área de dados é dividida em CLUSTERS (aqui, 4 setores = 2 KiB),
 *   numerados a partir de 2.
 * - A FAT é um vetor de entradas de 16 bits, uma por cluster: o valor é o
 *   PRÓXIMO cluster do arquivo (lista encadeada), 0 = livre ou
 *   0xFFF8..0xFFFF = fim da cadeia.
 * - Um diretório é um arquivo especial com entradas de 32 bytes (nome 8.3,
 *   atributos, datas, primeiro cluster e tamanho). A raiz é a exceção: tem
 *   posição e tamanho fixos, fora da área de dados.
 *
 * Detalhes e diagramas em docs/conceitos/06-sistema-de-arquivos.md.
 */

#include "fs/file.h"

/** Devolve a tabela de operações do driver para registrar na VFS. */
struct filesystem* fat16_init(void);

#endif

#ifndef PEACHOS_UACCESS_H
#define PEACHOS_UACCESS_H

/**
 * @file uaccess.h
 * @brief Cópia segura de dados entre o kernel e a memória de um processo.
 *
 * Por que não dá para simplesmente usar o ponteiro que o programa mandou?
 *
 *   1. O ponteiro é um endereço VIRTUAL do processo; o kernel roda com
 *      outro diretório de páginas. 0x003FF000 no processo é a pilha dele;
 *      no kernel, é outra coisa.
 *   2. O ponteiro pode ser malicioso ou bugado: NULL, apontar para o
 *      kernel, para uma página não mapeada, ou atravessar o fim de uma
 *      página válida.
 *
 * Estas funções percorrem o buffer página por página. Para cada página,
 * consultam o diretório do processo e exigem: presente + acessível ao
 * usuário (+ escrita permitida, ao gravar). Passando, copiam pelo endereço
 * FÍSICO (o kernel enxerga toda a memória física em identidade). Nenhum
 * mapeamento é alterado — diferente do copy_to_task original, que
 * remapeava a página do usuário e a liberava em seguida (bug P01).
 */

#include <stddef.h>
#include <stdint.h>

struct task;

/** Copia @p n bytes do usuário para o kernel. 0 ou -EFAULT. */
int copy_from_user(struct task* task, void* kdst, const void* usrc, size_t n);

/** Copia @p n bytes do kernel para o usuário. 0 ou -EFAULT. */
int copy_to_user(struct task* task, void* udst, const void* ksrc, size_t n);

/**
 * Copia uma string terminada em '\0' (no máximo @p max bytes, contando o
 * '\0'). Devolve o tamanho, -EFAULT ou -ENAMETOOLONG.
 */
int strncpy_from_user(struct task* task, char* kdst, const void* usrc, size_t max);

/**
 * Lê o @p index-ésimo argumento da syscall da pilha do usuário. O stub
 * da libpeach empilha os argumentos antes do `int 0x80`, então o
 * argumento i está em ESP + 4*i.
 */
int task_get_syscall_arg(struct task* task, int index, uint32_t* out);

#endif

#ifndef PEACHOS_USER_ERRNO_H
#define PEACHOS_USER_ERRNO_H

/**
 * @file errno.h
 * @brief Último erro de uma função da libpeach que devolve NULL/EOF
 *        (ex.: fopen). Valores POSITIVOS de peachos/errno.h.
 *
 *   FILE* f = fopen("x.txt", "r");
 *   if (!f) printf("erro: %s\n", peachos_strerror(errno));
 */

#include "peachos/errno.h"

extern int errno;

#endif

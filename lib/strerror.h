#ifndef PEACHOS_LIB_STRERROR_H
#define PEACHOS_LIB_STRERROR_H

/**
 * @file strerror.h
 * @brief Descrição em texto (ASCII, sem acentos: a fonte VGA é CP437) dos
 *        códigos de include/peachos/errno.h.
 */

/** Aceita o código positivo ou negativo. */
const char* peachos_strerror(int error);

#endif

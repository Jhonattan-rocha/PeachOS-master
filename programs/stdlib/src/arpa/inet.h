#ifndef PEACHOS_USER_ARPA_INET_H
#define PEACHOS_USER_ARPA_INET_H

/**
 * @file arpa/inet.h
 * @brief Endereços IPv4 em texto ("10.0.2.15") e de volta.
 *
 * Estas não são syscalls: seguem o POSIX à risca, inclusive no erro
 * (-1 e errno).
 */

#include "netinet/in.h"

#define INET_ADDRSTRLEN 16   /* "255.255.255.255" + '\0' */

/**
 * Texto → endereço (ordem de rede) em @p dst. Só a forma com quatro
 * números de 0 a 255, sem zeros à esquerda ("10.0.2.15").
 * @return 1 convertido, 0 texto inválido, -1 família desconhecida (errno)
 */
int inet_pton(int family, const char* src, void* dst);

/**
 * Endereço → texto em @p dst (@p size bytes).
 * @return dst, ou NULL (errno: EAFNOSUPPORT ou ENOSPC)
 */
const char* inet_ntop(int family, const void* src, char* dst, socklen_t size);

#endif

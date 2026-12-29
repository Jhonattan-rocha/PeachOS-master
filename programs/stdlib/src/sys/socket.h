#ifndef PEACHOS_USER_SYS_SOCKET_H
#define PEACHOS_USER_SYS_SOCKET_H

/**
 * @file sys/socket.h
 * @brief Sockets no estilo BSD (decisão R1, docs/design/rede.md).
 *
 * Mesmos nomes, argumentos e semântica do Unix, sobre as syscalls 35–41.
 * Uma diferença: como no resto da libpeach, o erro volta no PRÓPRIO
 * retorno, negativo (ex.: -EADDRINUSE), e não como -1 + errno. Uma camada
 * POSIX para código portado converte isso no lugar certo (etapa 5).
 *
 *   int fd = socket(AF_INET, SOCK_DGRAM, 0);
 *   struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(7) };
 *   inet_pton(AF_INET, "10.0.2.2", &to.sin_addr);
 *   sendto(fd, "oi", 2, 0, (struct sockaddr*)&to, sizeof(to));
 *
 * Por enquanto só UDP (SOCK_DGRAM). TCP chega na etapa 4e.
 */

#include <stddef.h>
#include <stdint.h>
#include "peachos/socket.h"
#include "sys/time.h"   /* struct timeval, para SO_RCVTIMEO */

typedef uint32_t socklen_t;
typedef uint16_t sa_family_t;

#define AF_UNSPEC PEACHOS_AF_UNSPEC
#define AF_INET   PEACHOS_AF_INET
#define PF_UNSPEC AF_UNSPEC
#define PF_INET   AF_INET

#define SOCK_STREAM PEACHOS_SOCK_STREAM
#define SOCK_DGRAM  PEACHOS_SOCK_DGRAM

#define SOL_SOCKET   PEACHOS_SOL_SOCKET
#define SO_BROADCAST PEACHOS_SO_BROADCAST
#define SO_RCVTIMEO  PEACHOS_SO_RCVTIMEO

#define MSG_PEEK     PEACHOS_MSG_PEEK
#define MSG_DONTWAIT PEACHOS_MSG_DONTWAIT

/** O endereço "genérico" das assinaturas; na prática, um sockaddr_in. */
struct sockaddr
{
    sa_family_t sa_family;
    char sa_data[14];
};

_Static_assert(sizeof(struct sockaddr) == sizeof(struct peachos_sockaddr_in), "ABI");
_Static_assert(sizeof(struct timeval) == sizeof(struct peachos_timeval), "ABI");

/** Cria um socket. @return fd, -EAFNOSUPPORT ou -EPROTONOSUPPORT */
int socket(int family, int type, int protocol);

/** Dá endereço e porta ao socket (porta 0 = o sistema escolhe). */
int bind(int fd, const struct sockaddr* addr, socklen_t len);

/** Fixa o destino padrão (send/write) e só recebe dele. AF_UNSPEC desfaz. */
int connect(int fd, const struct sockaddr* addr, socklen_t len);

/** @return bytes enviados, ou o erro (negativo) */
int sendto(int fd, const void* buf, size_t size, int flags, const struct sockaddr* to, socklen_t len);
int send(int fd, const void* buf, size_t size, int flags);

/**
 * Espera um datagrama (ou não, com MSG_DONTWAIT) e o copia. Se @p from
 * não for NULL, *len diz quanto cabe nele e recebe o tamanho real.
 * @return bytes recebidos, -EAGAIN (nada a tempo) ou outro erro
 */
int recvfrom(int fd, void* buf, size_t size, int flags, struct sockaddr* from, socklen_t* len);
int recv(int fd, void* buf, size_t size, int flags);

int setsockopt(int fd, int level, int option, const void* value, socklen_t len);

/** O endereço local (útil depois de uma porta escolhida pelo sistema). */
int getsockname(int fd, struct sockaddr* out, socklen_t* len);

#endif

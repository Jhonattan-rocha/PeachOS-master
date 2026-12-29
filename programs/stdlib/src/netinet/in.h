#ifndef PEACHOS_USER_NETINET_IN_H
#define PEACHOS_USER_NETINET_IN_H

/**
 * @file netinet/in.h
 * @brief Endereços IPv4 (sockaddr_in) e a ordem de bytes da rede.
 *
 * A rede é big-endian; o x86, little-endian. Portas e endereços dentro de
 * um sockaddr_in vão em ordem de rede: htons(53), htonl(INADDR_LOOPBACK).
 */

#include <stdint.h>
#include "sys/socket.h"

typedef uint32_t in_addr_t;
typedef uint16_t in_port_t;

struct in_addr
{
    in_addr_t s_addr;    /**< ordem de rede */
};

struct sockaddr_in
{
    sa_family_t sin_family;   /**< AF_INET        */
    in_port_t sin_port;       /**< ordem de rede  */
    struct in_addr sin_addr;
    uint8_t sin_zero[8];
};

_Static_assert(sizeof(struct sockaddr_in) == sizeof(struct peachos_sockaddr_in), "ABI");

/* Como no Unix, em ordem do HOST: use htonl(). */
#define INADDR_ANY       ((in_addr_t)0x00000000)
#define INADDR_BROADCAST ((in_addr_t)0xFFFFFFFF)
#define INADDR_LOOPBACK  ((in_addr_t)0x7F000001)   /* 127.0.0.1 */

#define IPPROTO_IP  PEACHOS_IPPROTO_IP
#define IPPROTO_TCP PEACHOS_IPPROTO_TCP
#define IPPROTO_UDP PEACHOS_IPPROTO_UDP

static inline uint16_t htons(uint16_t x)
{
    return (uint16_t)((x << 8) | (x >> 8));
}

static inline uint32_t htonl(uint32_t x)
{
    return __builtin_bswap32(x);
}

static inline uint16_t ntohs(uint16_t x)
{
    return htons(x);
}

static inline uint32_t ntohl(uint32_t x)
{
    return htonl(x);
}

#endif

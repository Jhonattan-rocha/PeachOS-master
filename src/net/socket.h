#ifndef PEACHOS_NET_SOCKET_H
#define PEACHOS_NET_SOCKET_H

/**
 * @file socket.h
 * @brief Sockets UDP do kernel: o que fica atrás das syscalls de socket.
 *
 * Este módulo não conhece processos nem a memória do usuário: recebe e
 * devolve dados do kernel. As syscalls (isr80h/net.c) copiam de e para o
 * usuário, bloqueiam a tarefa e cuidam do prazo. Por isso ele roda inteiro
 * nos testes de host, sobre a pilha de verdade e uma placa de mentira.
 *
 * A semântica é a do UDP no Unix:
 *   - sem bind, a primeira chamada a sendto/connect escolhe uma porta livre
 *     (efêmera, de 49152 a 65535);
 *   - connect fixa o destino padrão E filtra: só chega o que vem dele;
 *   - cada recvfrom entrega UM datagrama; se o buffer for menor, o resto do
 *     datagrama é descartado;
 *   - com a fila cheia, o datagrama que chega é descartado. O UDP não
 *     promete entrega: quem precisa de garantia retransmite (o TFTP faz).
 *
 * Endereços IP ficam em ordem de rede; portas, na ordem do x86.
 */

#include <stdbool.h>
#include <stdint.h>
#include "net/net.h"

#define SOCKET_MAX             16      /* no sistema inteiro           */
#define SOCKET_QUEUE           8       /* datagramas esperando leitura */
#define SOCKET_EPHEMERAL_FIRST 49152   /* faixa da IANA (RFC 6335)     */
#define SOCKET_EPHEMERAL_LAST  65535

struct socket_address
{
    uint32_t ip;      /* ordem de rede  */
    uint16_t port;    /* ordem do x86   */
};

struct socket_datagram
{
    uint32_t src_ip;
    uint16_t src_port;
    uint16_t len;
    uint8_t data[UDP_PAYLOAD_MAX];
};

struct socket
{
    int index;

    uint32_t local_ip;        /* 0 = qualquer endereço desta máquina */
    uint16_t local_port;      /* 0 = ainda sem porta                 */

    bool connected;
    struct socket_address remote;

    bool broadcast;           /* SO_BROADCAST                         */
    uint32_t recv_timeout_ms; /* SO_RCVTIMEO; 0 = sem prazo           */

    /* A tarefa bloqueada em recvfrom e o prazo dela (uso de isr80h/net.c). */
    void* waiter;
    bool timed;
    uint32_t deadline;

    uint32_t dropped;         /* descartados com a fila cheia         */
    int queue_head;
    int queue_count;
    struct socket_datagram queue[SOCKET_QUEUE];
};

/** Cria um socket. @return índice (>= 0), -EPROTONOSUPPORT ou -ENOMEM */
int socket_open(int type, int protocol);

/** Fecha: solta a porta e descarta o que estava na fila. */
int socket_close(int index);

/** O socket @p index, ou NULL. */
struct socket* socket_get(int index);

/**
 * Dá um endereço ao socket. @p port 0 = uma porta efêmera.
 * @return 0, -EINVARG (já tem porta), -EADDRNOTAVAIL (o IP não é nosso)
 *         ou -EADDRINUSE
 */
int socket_bind(int index, uint32_t ip, uint16_t port);

/** Fixa o destino padrão e passa a aceitar só o que vem dele. */
int socket_connect(int index, const struct socket_address* remote);
/** Desfaz o connect (connect com AF_UNSPEC no Unix). */
int socket_disconnect(int index);

/**
 * Envia um datagrama para @p to, ou para o destino do connect se NULL.
 * @return @p len, -EMSGSIZE, -EDESTADDRREQ, -EACCES (broadcast sem
 *         SO_BROADCAST), -EINVARG, -ENETUNREACH ou -EAGAIN
 */
int socket_sendto(int index, const void* data, uint32_t len, const struct socket_address* to);

/**
 * Copia o primeiro datagrama da fila (até @p len bytes) e o tira da fila,
 * a menos que @p flags tenha PEACHOS_MSG_PEEK.
 * @return bytes copiados, -EAGAIN (fila vazia) ou -EINVARG (flags)
 */
int socket_recvfrom(int index, void* buf, uint32_t len, int flags, struct socket_address* from);

/** Tira o primeiro datagrama da fila sem lê-lo. */
void socket_discard(int index);

bool socket_readable(int index);

/** Fecha todos (testes). */
void socket_reset(void);

/**
 * Chegou um datagrama para quem esperava em @p waiter. Implementada por
 * quem usa o módulo: o kernel acorda a tarefa; os testes, contam.
 */
void socket_wakeup(void* waiter);

#endif

/*
 * Sockets UDP do kernel (veja socket.h). Cada socket com porta se registra
 * na tabela de portas do UDP (net.c); os datagramas que chegam entram na
 * fila do socket até alguém chamar recvfrom.
 */

#include "net/socket.h"
#include "memory/heap/kheap.h"
#include "peachos/socket.h"
#include "lib/string.h"
#include "status.h"

static struct socket* sockets[SOCKET_MAX];
static uint16_t next_ephemeral = SOCKET_EPHEMERAL_FIRST;

struct socket* socket_get(int index)
{
    if (index < 0 || index >= SOCKET_MAX)
    {
        return NULL;
    }
    return sockets[index];
}

int socket_open(int type, int protocol)
{
    if (type != PEACHOS_SOCK_DGRAM ||
        (protocol != PEACHOS_IPPROTO_IP && protocol != PEACHOS_IPPROTO_UDP))
    {
        return -EPROTONOSUPPORT;   /* TCP vem na etapa 4e */
    }
    for (int i = 0; i < SOCKET_MAX; i++)
    {
        if (!sockets[i])
        {
            struct socket* s = kzalloc(sizeof(struct socket));
            if (!s)
            {
                return -ENOMEM;
            }
            s->index = i;
            sockets[i] = s;
            return i;
        }
    }
    return -ENOMEM;
}

int socket_close(int index)
{
    struct socket* s = socket_get(index);
    if (!s)
    {
        return -EBADF;
    }
    if (s->local_port)
    {
        net_udp_unbind(s->local_port);
    }
    sockets[index] = NULL;
    kfree(s);
    return PEACHOS_ALL_OK;
}

void socket_reset(void)
{
    for (int i = 0; i < SOCKET_MAX; i++)
    {
        if (sockets[i])
        {
            socket_close(i);
        }
    }
    next_ephemeral = SOCKET_EPHEMERAL_FIRST;
}

/* ---- Recepção (chamada pela pilha, com as interrupções desligadas) -------- */

static void deliver(void* context, const struct net_udp_datagram* d)
{
    struct socket* s = context;
    if (s->local_ip && s->local_ip != d->dst_ip)
    {
        return;   /* preso a outro endereço nosso (e broadcast não é ele) */
    }
    if (s->connected && (d->src_ip != s->remote.ip || d->src_port != s->remote.port))
    {
        return;   /* conectado: só o que vem do outro lado */
    }
    if (s->queue_count == SOCKET_QUEUE)
    {
        s->dropped++;
        return;
    }
    struct socket_datagram* slot = &s->queue[(s->queue_head + s->queue_count) % SOCKET_QUEUE];
    slot->src_ip = d->src_ip;
    slot->src_port = d->src_port;
    slot->len = d->len;
    memcpy(slot->data, d->data, d->len);
    s->queue_count++;
    if (s->waiter)
    {
        socket_wakeup(s->waiter);
    }
}

/* ---- Endereço local ----------------------------------------------------------- */

static int bind_port(struct socket* s, uint16_t port)
{
    int res = net_udp_bind(port, deliver, s);
    if (res == PEACHOS_ALL_OK)
    {
        s->local_port = port;
    }
    return res;
}

/* A próxima porta livre da faixa efêmera, em rodízio. */
static int bind_ephemeral(struct socket* s)
{
    const uint32_t range = SOCKET_EPHEMERAL_LAST - SOCKET_EPHEMERAL_FIRST + 1;
    for (uint32_t tries = 0; tries < range; tries++)
    {
        uint16_t port = next_ephemeral;
        next_ephemeral = port == SOCKET_EPHEMERAL_LAST ? SOCKET_EPHEMERAL_FIRST : (uint16_t)(port + 1);
        int res = bind_port(s, port);
        if (res != -EADDRINUSE)
        {
            return res;
        }
    }
    return -EADDRINUSE;
}

int socket_bind(int index, uint32_t ip, uint16_t port)
{
    struct socket* s = socket_get(index);
    if (!s)
    {
        return -EBADF;
    }
    if (s->local_port)
    {
        return -EINVARG;   /* bind só uma vez, como no Unix */
    }
    if (ip && !net_is_local_address(ip))
    {
        return -EADDRNOTAVAIL;
    }
    int res = port ? bind_port(s, port) : bind_ephemeral(s);
    if (res == PEACHOS_ALL_OK)
    {
        s->local_ip = ip;
    }
    return res;
}

/* ---- Destino --------------------------------------------------------------- */

/* Pode enviar deste socket para @p to? */
static int check_destination(struct socket* s, const struct socket_address* to)
{
    if (to->ip == 0 || to->port == 0)
    {
        return -EINVARG;
    }
    if (net_is_broadcast(to->ip) && !s->broadcast)
    {
        return -EACCES;   /* broadcast só de propósito (SO_BROADCAST) */
    }
    if (net_is_loopback(s->local_ip) && !net_is_loopback(to->ip))
    {
        return -EINVARG;  /* preso ao 127.0.0.1: não fala com a rede */
    }
    return s->local_port ? PEACHOS_ALL_OK : bind_ephemeral(s);
}

int socket_connect(int index, const struct socket_address* remote)
{
    struct socket* s = socket_get(index);
    if (!s)
    {
        return -EBADF;
    }
    int res = check_destination(s, remote);
    if (res < 0)
    {
        return res;
    }
    s->remote = *remote;
    s->connected = true;
    return PEACHOS_ALL_OK;
}

int socket_disconnect(int index)
{
    struct socket* s = socket_get(index);
    if (!s)
    {
        return -EBADF;
    }
    s->connected = false;
    memset(&s->remote, 0, sizeof(s->remote));
    return PEACHOS_ALL_OK;
}

/* ---- Envio -------------------------------------------------------------------- */

int socket_sendto(int index, const void* data, uint32_t len, const struct socket_address* to)
{
    struct socket* s = socket_get(index);
    if (!s)
    {
        return -EBADF;
    }
    if (len > UDP_PAYLOAD_MAX)
    {
        return -EMSGSIZE;
    }
    if (!to)
    {
        if (!s->connected)
        {
            return -EDESTADDRREQ;
        }
        to = &s->remote;
    }
    int res = check_destination(s, to);
    if (res < 0)
    {
        return res;
    }
    res = net_send_udp_from(s->local_ip, s->local_port, to->ip, to->port, data, (uint16_t)len);
    return res < 0 ? res : (int)len;
}

/* ---- Leitura ------------------------------------------------------------------- */

int socket_recvfrom(int index, void* buf, uint32_t len, int flags, struct socket_address* from)
{
    struct socket* s = socket_get(index);
    if (!s)
    {
        return -EBADF;
    }
    if (flags & ~(PEACHOS_MSG_PEEK | PEACHOS_MSG_DONTWAIT))
    {
        return -EINVARG;
    }
    if (!s->queue_count)
    {
        return -EAGAIN;
    }
    const struct socket_datagram* d = &s->queue[s->queue_head];
    uint32_t n = len < d->len ? len : d->len;
    memcpy(buf, d->data, n);
    if (from)
    {
        from->ip = d->src_ip;
        from->port = d->src_port;
    }
    if (!(flags & PEACHOS_MSG_PEEK))
    {
        socket_discard(index);
    }
    return (int)n;
}

void socket_discard(int index)
{
    struct socket* s = socket_get(index);
    if (s && s->queue_count)
    {
        s->queue_head = (s->queue_head + 1) % SOCKET_QUEUE;
        s->queue_count--;
    }
}

bool socket_readable(int index)
{
    struct socket* s = socket_get(index);
    return s && s->queue_count > 0;
}

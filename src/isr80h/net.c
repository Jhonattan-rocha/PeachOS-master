/*
 * Syscalls de socket (etapa 4b; ABI em include/peachos/socket.h).
 *
 * Aqui fica só o que depende do processo: achar o socket pelo fd, copiar
 * dados e endereços de e para o usuário e bloquear a tarefa. A semântica do
 * UDP está em net/socket.c, que roda nos testes de host.
 */

#include "isr80h/isr80h.h"
#include "task/task.h"
#include "task/process.h"
#include "task/uaccess.h"
#include "net/net.h"
#include "net/socket.h"
#include "drivers/pit.h"
#include "peachos/socket.h"
#include "lib/string.h"
#include "status.h"
#include "config.h"

/* Maior prazo aceito: as contas de prazo usam a diferença de ticks com
 * sinal (31 bits). 2^30 ticks a 100 Hz dão mais de 120 dias. */
#define MAX_TIMEOUT_TICKS 0x40000000u

/* O índice do socket atrás do fd, ou o erro. */
static int socket_of(struct task* task, int fd)
{
    int target = process_fd_get(task->process, fd);
    if (target < 0)
    {
        return target;
    }
    if (!process_fd_is_socket(target))
    {
        return -ENOTSOCK;
    }
    return process_fd_socket_index(target);
}

#define SOCKET_ARG(task, index, var)                 \
    do                                               \
    {                                                \
        int _fd;                                     \
        SYSCALL_ARG(task, index, _fd);               \
        (var) = socket_of((task), _fd);              \
        if ((var) < 0)                               \
        {                                            \
            return (var);                            \
        }                                            \
    } while (0)

/* Lê um peachos_sockaddr_in do usuário. */
static int read_address(struct task* task, uint32_t ptr, uint32_t len, struct socket_address* out)
{
    struct peachos_sockaddr_in addr;
    if (len < sizeof(addr))
    {
        return -EINVARG;
    }
    int res = copy_from_user(task, &addr, (const void*)ptr, sizeof(addr));
    if (res < 0)
    {
        return res;
    }
    if (addr.family != PEACHOS_AF_INET)
    {
        return -EAFNOSUPPORT;
    }
    out->ip = addr.addr;
    out->port = net_ntohs(addr.port);
    return PEACHOS_ALL_OK;
}

/*
 * Devolve um endereço como no Unix: *len_ptr diz quanto cabe em addr_ptr;
 * copia até isso e grava em *len_ptr o tamanho de verdade (16).
 */
static int write_address(struct task* task, uint32_t addr_ptr, uint32_t len_ptr, const struct socket_address* a)
{
    uint32_t room;
    int res = copy_from_user(task, &room, (const void*)len_ptr, sizeof(room));
    if (res < 0)
    {
        return res;
    }
    struct peachos_sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.family = PEACHOS_AF_INET;
    addr.port = net_htons(a->port);
    addr.addr = a->ip;
    res = copy_to_user(task, (void*)addr_ptr, &addr, room < sizeof(addr) ? room : sizeof(addr));
    if (res < 0)
    {
        return res;
    }
    uint32_t real = sizeof(addr);
    return copy_to_user(task, (void*)len_ptr, &real, sizeof(real));
}

/* SYS_SOCKET(family, type, protocol) → fd */
int isr80h_command_socket(struct task* task)
{
    int family, type, protocol;
    SYSCALL_ARG(task, 0, family);
    SYSCALL_ARG(task, 1, type);
    SYSCALL_ARG(task, 2, protocol);
    if (family != PEACHOS_AF_INET)
    {
        return -EAFNOSUPPORT;
    }

    int index = socket_open(type, protocol);
    if (index < 0)
    {
        return index;
    }
    int fd = process_fd_install(task->process, PROCESS_FD_SOCKET + index);
    if (fd < 0)
    {
        socket_close(index);
    }
    return fd;
}

/* SYS_BIND(fd, addr, len) */
int isr80h_command_bind(struct task* task)
{
    int index;
    uint32_t addr_ptr, len;
    SOCKET_ARG(task, 0, index);
    SYSCALL_ARG(task, 1, addr_ptr);
    SYSCALL_ARG(task, 2, len);

    struct socket_address addr;
    int res = read_address(task, addr_ptr, len, &addr);
    return res < 0 ? res : socket_bind(index, addr.ip, addr.port);
}

/* SYS_CONNECT(fd, addr, len). Com AF_UNSPEC, desfaz a associação. */
int isr80h_command_connect(struct task* task)
{
    int index;
    uint32_t addr_ptr, len;
    SOCKET_ARG(task, 0, index);
    SYSCALL_ARG(task, 1, addr_ptr);
    SYSCALL_ARG(task, 2, len);

    uint16_t family;
    if (len < sizeof(family))
    {
        return -EINVARG;
    }
    int res = copy_from_user(task, &family, (const void*)addr_ptr, sizeof(family));
    if (res < 0)
    {
        return res;
    }
    if (family == PEACHOS_AF_UNSPEC)
    {
        return socket_disconnect(index);
    }

    struct socket_address addr;
    res = read_address(task, addr_ptr, len, &addr);
    return res < 0 ? res : socket_connect(index, &addr);
}

/* Os dados passam por aqui entre o usuário e a pilha. Um buffer só basta:
 * o kernel roda com as interrupções desligadas, uma syscall por vez. */
static uint8_t datagram[UDP_PAYLOAD_MAX];

static int socket_send(struct task* task, int index, uint32_t buf_ptr, uint32_t size, int flags,
                       const struct socket_address* to)
{
    if (flags & ~PEACHOS_MSG_DONTWAIT)
    {
        return -EINVARG;   /* enviar nunca bloqueia: DONTWAIT não muda nada */
    }
    if (size > sizeof(datagram))
    {
        return -EMSGSIZE;
    }
    int res = copy_from_user(task, datagram, (const void*)buf_ptr, size);
    if (res < 0)
    {
        return res;
    }
    return socket_sendto(index, datagram, size, to);
}

/* SYS_SENDTO(fd, buf, size, flags, to, to_len) → bytes */
int isr80h_command_sendto(struct task* task)
{
    int index, flags;
    uint32_t buf_ptr, size, to_ptr, to_len;
    SOCKET_ARG(task, 0, index);
    SYSCALL_ARG(task, 1, buf_ptr);
    SYSCALL_ARG(task, 2, size);
    SYSCALL_ARG(task, 3, flags);
    SYSCALL_ARG(task, 4, to_ptr);
    SYSCALL_ARG(task, 5, to_len);

    struct socket_address to;
    if (to_ptr)
    {
        int res = read_address(task, to_ptr, to_len, &to);
        if (res < 0)
        {
            return res;
        }
    }
    return socket_send(task, index, buf_ptr, size, flags, to_ptr ? &to : NULL);
}

int isr80h_socket_write(struct task* task, int index, uint32_t buf_ptr, uint32_t size)
{
    return socket_send(task, index, buf_ptr, size, 0, NULL);
}

static uint32_t ms_to_ticks(uint32_t ms)
{
    uint64_t ticks = ((uint64_t)ms * PEACHOS_TIMER_HZ + 999) / 1000;
    return ticks < MAX_TIMEOUT_TICKS ? (uint32_t)ticks : MAX_TIMEOUT_TICKS;
}

/*
 * Fila vazia: bloqueia até chegar um datagrama (socket.c chama
 * socket_wakeup) ou vencer o SO_RCVTIMEO (o timer acorda a tarefa). A
 * syscall inteira roda de novo ao acordar; `waiter == task` diz que esta é
 * uma volta, e aí o prazo é o da primeira vez, não um novo.
 *
 * Só retorna quando o prazo venceu (-EAGAIN, como no Unix).
 */
static int wait_for_datagram(struct task* task, struct socket* s)
{
    uint32_t now = pit_ticks();
    if (s->waiter != task)
    {
        s->waiter = task;
        s->timed = s->recv_timeout_ms != 0;
        s->deadline = now + ms_to_ticks(s->recv_timeout_ms);
    }
    else if (s->timed && (int32_t)(now - s->deadline) >= 0)
    {
        s->waiter = NULL;
        return -EAGAIN;
    }

    if (s->timed)
    {
        isr80h_block_and_restart_until(task, WAIT_SOCKET, s->deadline);
    }
    isr80h_block_and_restart(task, WAIT_SOCKET);
}

static int socket_receive(struct task* task, int index, uint32_t buf_ptr, uint32_t size, int flags,
                          uint32_t from_ptr, uint32_t from_len_ptr)
{
    struct socket* s = socket_get(index);
    struct socket_address from;
    uint32_t want = size < sizeof(datagram) ? size : sizeof(datagram);

    /* Primeiro só olha (PEEK): se a cópia para o usuário falhar, o
     * datagrama continua na fila. */
    int n = socket_recvfrom(index, datagram, want, flags | PEACHOS_MSG_PEEK, &from);
    if (n == -EAGAIN && !(flags & PEACHOS_MSG_DONTWAIT))
    {
        return wait_for_datagram(task, s);
    }
    s->waiter = NULL;
    if (n < 0)
    {
        return n;
    }

    int res = copy_to_user(task, (void*)buf_ptr, datagram, (size_t)n);
    if (res == PEACHOS_ALL_OK && from_ptr)
    {
        res = write_address(task, from_ptr, from_len_ptr, &from);
    }
    if (res < 0)
    {
        return res;
    }
    if (!(flags & PEACHOS_MSG_PEEK))
    {
        socket_discard(index);
    }
    return n;
}

/* SYS_RECVFROM(fd, buf, size, flags, from, from_len) → bytes */
int isr80h_command_recvfrom(struct task* task)
{
    int index, flags;
    uint32_t buf_ptr, size, from_ptr, from_len_ptr;
    SOCKET_ARG(task, 0, index);
    SYSCALL_ARG(task, 1, buf_ptr);
    SYSCALL_ARG(task, 2, size);
    SYSCALL_ARG(task, 3, flags);
    SYSCALL_ARG(task, 4, from_ptr);
    SYSCALL_ARG(task, 5, from_len_ptr);
    return socket_receive(task, index, buf_ptr, size, flags, from_ptr, from_len_ptr);
}

int isr80h_socket_read(struct task* task, int index, uint32_t buf_ptr, uint32_t size)
{
    return socket_receive(task, index, buf_ptr, size, 0, 0, 0);
}

/* SYS_SETSOCKOPT(fd, level, option, value, len) */
int isr80h_command_setsockopt(struct task* task)
{
    int index, level, option;
    uint32_t value_ptr, len;
    SOCKET_ARG(task, 0, index);
    SYSCALL_ARG(task, 1, level);
    SYSCALL_ARG(task, 2, option);
    SYSCALL_ARG(task, 3, value_ptr);
    SYSCALL_ARG(task, 4, len);

    struct socket* s = socket_get(index);
    if (level != PEACHOS_SOL_SOCKET)
    {
        return -ENOPROTOOPT;
    }
    if (option == PEACHOS_SO_BROADCAST)
    {
        int32_t on;
        if (len < sizeof(on))
        {
            return -EINVARG;
        }
        int res = copy_from_user(task, &on, (const void*)value_ptr, sizeof(on));
        if (res == PEACHOS_ALL_OK)
        {
            s->broadcast = on != 0;
        }
        return res;
    }
    if (option == PEACHOS_SO_RCVTIMEO)
    {
        struct peachos_timeval tv;
        if (len < sizeof(tv))
        {
            return -EINVARG;
        }
        int res = copy_from_user(task, &tv, (const void*)value_ptr, sizeof(tv));
        if (res < 0)
        {
            return res;
        }
        if (tv.sec < 0 || tv.usec < 0 || tv.usec >= 1000000)
        {
            return -EINVARG;
        }
        /* Arredonda para cima: 1 µs ainda é um prazo, não "para sempre". */
        uint64_t ms = (uint64_t)tv.sec * 1000 + ((uint32_t)tv.usec + 999) / 1000;
        s->recv_timeout_ms = ms < 0xFFFFFFFFu ? (uint32_t)ms : 0xFFFFFFFFu;
        return PEACHOS_ALL_OK;
    }
    return -ENOPROTOOPT;
}

/* SYS_GETSOCKNAME(fd, out, len) */
int isr80h_command_getsockname(struct task* task)
{
    int index;
    uint32_t addr_ptr, len_ptr;
    SOCKET_ARG(task, 0, index);
    SYSCALL_ARG(task, 1, addr_ptr);
    SYSCALL_ARG(task, 2, len_ptr);

    struct socket* s = socket_get(index);
    struct socket_address local = { .ip = s->local_ip, .port = s->local_port };
    return write_address(task, addr_ptr, len_ptr, &local);
}

/* SYS_NETINFO(index, out): a placa @p index (só há a 0, "eth0"). */
int isr80h_command_netinfo(struct task* task)
{
    int index;
    uint32_t out_ptr;
    SYSCALL_ARG(task, 0, index);
    SYSCALL_ARG(task, 1, out_ptr);

    struct net_device* dev = net_device();
    if (index != 0 || !dev)
    {
        return -ENODEV;
    }
    const struct net_config* c = net_config();
    const struct net_stats* st = net_stats();
    struct peachos_netinfo info;
    memset(&info, 0, sizeof(info));
    strlcpy(info.name, "eth0", sizeof(info.name));
    strlcpy(info.driver, dev->name, sizeof(info.driver));
    memcpy(info.mac, dev->mac, sizeof(info.mac));
    info.link_up = dev->link_up;
    info.configured = c->configured;
    info.ip = c->ip;
    info.netmask = c->netmask;
    info.gateway = c->gateway;
    info.dns = c->dns;
    info.dhcp_server = c->dhcp_server;
    info.lease_seconds = c->lease_seconds;
    info.rx_packets = st->rx_packets;
    info.rx_bytes = st->rx_bytes;
    info.tx_packets = st->tx_packets;
    info.tx_bytes = st->tx_bytes;
    return copy_to_user(task, (void*)out_ptr, &info, sizeof(info));
}

/* O socket recebeu um datagrama: acorda a tarefa que esperava por ele. */
void socket_wakeup(void* waiter)
{
    struct task* task = waiter;
    if (task->state == TASK_BLOCKED && task->wait == WAIT_SOCKET)
    {
        task_unblock(task);   /* a syscall roda de novo e acha o datagrama */
    }
}

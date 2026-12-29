/*
 * Sockets UDP do kernel (src/net/socket.c) sobre a pilha de verdade e a
 * placa de mentira de net_fixtures.h. Aqui fica a semântica (portas,
 * connect, fila, filtros); as syscalls, o bloqueio e o prazo são testados
 * dentro do PeachOS (selftest sockets).
 */

#include "tests/unit/test.h"
#include "tests/unit/stubs.h"
#include "net/net.h"
#include "net/socket.h"
#include "peachos/socket.h"
#include "status.h"
#include <string.h>

#include "tests/unit/net_fixtures.h"

#define LOOPBACK ip_addr(127, 0, 0, 1)

/* socket_wakeup: o kernel acorda a tarefa; aqui só contamos. */
static int wakeups;
static void* last_waiter;
void socket_wakeup(void* waiter)
{
    wakeups++;
    last_waiter = waiter;
}

static void learn_server_mac(void);

static void reset(void)
{
    socket_reset();
    configure();
    learn_server_mac();
    wakeups = 0;
    last_waiter = NULL;
}

static int open_bound(uint32_t ip, uint16_t port)
{
    int s = socket_open(PEACHOS_SOCK_DGRAM, 0);
    if (s >= 0 && socket_bind(s, ip, port) < 0)
    {
        socket_close(s);
        return -1;
    }
    return s;
}

static int send_to(int s, uint32_t ip, uint16_t port, const char* text)
{
    struct socket_address to = { ip, port };
    return socket_sendto(s, text, (uint32_t)strlen(text), &to);
}

/* Um datagrama que chega pelo cabo, do servidor. */
static void arrive(uint32_t dst, uint16_t sport, uint16_t dport, const char* text)
{
    uint8_t frame[ETH_FRAME_MAX];
    const uint8_t* mac = dst == IP_BROADCAST ? broadcast_mac : dev.mac;
    net_receive(frame, build_udp(frame, mac, SERVER_IP, dst, sport, dport, (const uint8_t*)text,
                                 (uint16_t)strlen(text)));
}

/* O servidor responde a um ARP: o MAC dele vai para o cache, e o que for
 * enviado para ele sai na hora (em vez de esperar na fila do ARP). */
static void learn_server_mac(void)
{
    uint8_t arp[14 + 28];
    memset(arp, 0, sizeof(arp));
    memcpy(arp, dev.mac, 6);
    memcpy(arp + 6, server_mac, 6);
    arp[12] = 0x08, arp[13] = 0x06;
    uint8_t* p = arp + 14;
    p[1] = 1, p[2] = 0x08, p[4] = 6, p[5] = 4, p[7] = 2;   /* Ethernet, IPv4, resposta */
    uint32_t server = SERVER_IP, us = OUR_IP;
    memcpy(p + 8, server_mac, 6);
    memcpy(p + 14, &server, 4);
    memcpy(p + 18, dev.mac, 6);
    memcpy(p + 24, &us, 4);
    net_receive(arp, sizeof(arp));
}

/* Lê um datagrama como texto. */
static int read_text(int s, char* out, size_t size, struct socket_address* from)
{
    int n = socket_recvfrom(s, out, (uint32_t)(size - 1), 0, from);
    out[n > 0 ? n : 0] = '\0';
    return n;
}

/* Conta quantos datagramas tem a fila (e a esvazia). */
static int drain(int s)
{
    char buf[64];
    int count = 0;
    while (socket_recvfrom(s, buf, sizeof(buf), 0, NULL) >= 0)
    {
        count++;
    }
    return count;
}

/* ---- testes --------------------------------------------------------------- */

TEST(open_and_close)
{
    reset();
    size_t blocks = test_heap_used_blocks();
    CHECK_EQ(socket_open(PEACHOS_SOCK_STREAM, 0), -EPROTONOSUPPORT);
    CHECK_EQ(socket_open(PEACHOS_SOCK_DGRAM, PEACHOS_IPPROTO_TCP), -EPROTONOSUPPORT);
    CHECK_EQ(socket_open(PEACHOS_SOCK_DGRAM, PEACHOS_IPPROTO_UDP), 0);

    int all[SOCKET_MAX];
    all[0] = 0;
    for (int i = 1; i < SOCKET_MAX; i++)
    {
        all[i] = socket_open(PEACHOS_SOCK_DGRAM, 0);
        CHECK_EQ(all[i], i);
    }
    CHECK_EQ(socket_open(PEACHOS_SOCK_DGRAM, 0), -ENOMEM);   /* tabela cheia */
    CHECK(test_heap_used_blocks() > blocks);
    for (int i = 0; i < SOCKET_MAX; i++)
    {
        CHECK_EQ(socket_close(all[i]), PEACHOS_ALL_OK);
    }
    CHECK_EQ(socket_close(3), -EBADF);
    CHECK(socket_get(3) == NULL && socket_get(-1) == NULL && socket_get(SOCKET_MAX) == NULL);
    CHECK_EQ(socket_open(PEACHOS_SOCK_DGRAM, 0), 0);          /* reaproveita o lugar */
    socket_close(0);
    CHECK_EQ(test_heap_used_blocks(), blocks);                 /* nada vazou */
}

TEST(bind_rules)
{
    reset();
    int a = open_bound(0, 7000);
    CHECK(a >= 0);
    CHECK_EQ(socket_get(a)->local_port, 7000);
    CHECK(net_udp_port_in_use(7000));

    int b = socket_open(PEACHOS_SOCK_DGRAM, 0);
    CHECK_EQ(socket_bind(b, 0, 7000), -EADDRINUSE);
    CHECK_EQ(socket_bind(b, ip_addr(10, 0, 2, 99), 7001), -EADDRNOTAVAIL);   /* não é nosso */
    CHECK_EQ(socket_bind(b, IP_BROADCAST, 7001), -EADDRNOTAVAIL);
    CHECK_EQ(socket_bind(b, OUR_IP, 7001), PEACHOS_ALL_OK);
    CHECK_EQ(socket_bind(b, OUR_IP, 7002), -EINVARG);                       /* uma vez só */
    CHECK_EQ(socket_bind(a, LOOPBACK, 0), -EINVARG);

    /* Antes do DHCP, o IP ainda não é nosso; o loopback sempre é. */
    socket_reset();
    fresh();
    int c = socket_open(PEACHOS_SOCK_DGRAM, 0);
    CHECK_EQ(socket_bind(c, OUR_IP, 7003), -EADDRNOTAVAIL);
    CHECK_EQ(socket_bind(c, ip_addr(127, 9, 9, 9), 7003), PEACHOS_ALL_OK);

    /* close solta a porta. */
    socket_close(c);
    CHECK(!net_udp_port_in_use(7003));
    CHECK(open_bound(0, 7003) >= 0);
}

TEST(ephemeral_ports)
{
    reset();
    int a = socket_open(PEACHOS_SOCK_DGRAM, 0);
    CHECK_EQ(socket_bind(a, 0, 0), PEACHOS_ALL_OK);
    CHECK_EQ(socket_get(a)->local_port, SOCKET_EPHEMERAL_FIRST);

    /* A próxima está ocupada por um bind explícito: pula. */
    int busy = open_bound(0, SOCKET_EPHEMERAL_FIRST + 1);
    int b = socket_open(PEACHOS_SOCK_DGRAM, 0);
    CHECK_EQ(send_to(b, LOOPBACK, 9, "x"), 1);   /* sem bind: escolhe ao enviar */
    CHECK_EQ(socket_get(b)->local_port, SOCKET_EPHEMERAL_FIRST + 2);
    CHECK_EQ(socket_get(b)->local_ip, 0u);

    /* connect também escolhe. */
    int c = socket_open(PEACHOS_SOCK_DGRAM, 0);
    struct socket_address remote = { SERVER_IP, 53 };
    CHECK_EQ(socket_connect(c, &remote), PEACHOS_ALL_OK);
    CHECK_EQ(socket_get(c)->local_port, SOCKET_EPHEMERAL_FIRST + 3);

    /* Dá a volta no fim da faixa. */
    socket_reset();
    for (uint32_t port = SOCKET_EPHEMERAL_FIRST; port < SOCKET_EPHEMERAL_LAST; port++)
    {
        int s = socket_open(PEACHOS_SOCK_DGRAM, 0);
        socket_bind(s, 0, 0);
        socket_close(s);
    }
    int last = socket_open(PEACHOS_SOCK_DGRAM, 0);
    CHECK_EQ(socket_bind(last, 0, 0), PEACHOS_ALL_OK);
    CHECK_EQ(socket_get(last)->local_port, SOCKET_EPHEMERAL_LAST);
    int wrapped = socket_open(PEACHOS_SOCK_DGRAM, 0);
    CHECK_EQ(socket_bind(wrapped, 0, 0), PEACHOS_ALL_OK);
    CHECK_EQ(socket_get(wrapped)->local_port, SOCKET_EPHEMERAL_FIRST);
    (void)busy;
}

/* O que um socket envia sai certo no cabo. */
TEST(sends_to_the_wire)
{
    reset();
    int s = open_bound(0, 7000);
    uint32_t server = SERVER_IP, us = OUR_IP;
    int before = sent_count;
    CHECK_EQ(send_to(s, SERVER_IP, 5353, "consulta"), 8);
    CHECK_EQ(sent_count, before + 1);
    const uint8_t* f = last_sent();
    CHECK(memcmp(f, server_mac, 6) == 0 && memcmp(f + 6, dev.mac, 6) == 0);
    CHECK(ip_checksum_ok(f) && udp_checksum_ok(f));
    CHECK(memcmp(f + 14 + 12, &us, 4) == 0 && memcmp(f + 14 + 16, &server, 4) == 0);
    CHECK_EQ(f[14 + 20] << 8 | f[14 + 21], 7000);
    CHECK_EQ(f[14 + 22] << 8 | f[14 + 23], 5353);
    CHECK(memcmp(f + 14 + 28, "consulta", 8) == 0);

    /* Broadcast só com SO_BROADCAST, e aí sai para ff:ff:ff:ff:ff:ff. */
    CHECK_EQ(send_to(s, IP_BROADCAST, 9, "todos"), -EACCES);
    CHECK_EQ(send_to(s, ip_addr(10, 0, 2, 255), 9, "rede"), -EACCES);
    socket_get(s)->broadcast = true;
    CHECK_EQ(send_to(s, IP_BROADCAST, 9, "todos"), 5);
    CHECK(memcmp(last_sent(), broadcast_mac, 6) == 0);
}

TEST(send_errors)
{
    reset();
    static char big[UDP_PAYLOAD_MAX + 1];
    int s = socket_open(PEACHOS_SOCK_DGRAM, 0);
    struct socket_address to = { SERVER_IP, 9 };
    CHECK_EQ(socket_sendto(s, big, sizeof(big), &to), -EMSGSIZE);
    CHECK_EQ(socket_sendto(s, "x", 1, NULL), -EDESTADDRREQ);
    CHECK_EQ(send_to(s, SERVER_IP, 0, "x"), -EINVARG);
    CHECK_EQ(send_to(s, 0, 9, "x"), -EINVARG);
    CHECK_EQ(socket_get(s)->local_port, 0);   /* um envio recusado não prende porta */
    CHECK_EQ(socket_sendto(42, "x", 1, &to), -EBADF);

    int lo = open_bound(LOOPBACK, 7000);
    CHECK_EQ(send_to(lo, SERVER_IP, 9, "x"), -EINVARG);   /* preso ao 127.0.0.1 */

    socket_reset();
    fresh();   /* sem DHCP: sem rota */
    s = socket_open(PEACHOS_SOCK_DGRAM, 0);
    CHECK_EQ(send_to(s, SERVER_IP, 9, "x"), -ENETUNREACH);
}

TEST(receives_from_the_wire)
{
    reset();
    int s = open_bound(0, 7000);
    int marker;
    socket_get(s)->waiter = &marker;
    arrive(OUR_IP, 4000, 7000, "primeiro");
    arrive(OUR_IP, 4001, 7000, "segundo");
    CHECK_EQ(wakeups, 2);
    CHECK(last_waiter == &marker);
    CHECK(socket_readable(s));

    char buf[64];
    struct socket_address from;
    CHECK_EQ(socket_recvfrom(s, buf, 3, PEACHOS_MSG_PEEK, &from), 3);   /* olha */
    CHECK(memcmp(buf, "pri", 3) == 0);
    CHECK_EQ(read_text(s, buf, sizeof(buf), &from), 8);                 /* tira */
    CHECK_STR(buf, "primeiro");
    CHECK(from.ip == SERVER_IP && from.port == 4000);
    CHECK_EQ(socket_recvfrom(s, buf, 3, 0, NULL), 3);                    /* corta... */
    CHECK_EQ(socket_recvfrom(s, buf, sizeof(buf), 0, NULL), -EAGAIN);    /* ...e o resto some */
    CHECK(!socket_readable(s));
    CHECK_EQ(socket_recvfrom(s, buf, sizeof(buf), 0x1000, NULL), -EINVARG);

    /* Fila cheia: o que chega depois é descartado, o que estava fica. */
    for (int i = 0; i < SOCKET_QUEUE + 3; i++)
    {
        char text[8] = { 'd', (char)('0' + i), 0 };
        arrive(OUR_IP, 4000, 7000, text);
    }
    CHECK_EQ(socket_get(s)->dropped, 3u);
    CHECK_EQ(read_text(s, buf, sizeof(buf), NULL), 2);
    CHECK_STR(buf, "d0");
    CHECK_EQ(drain(s), SOCKET_QUEUE - 1);

    /* Um datagrama vazio também é um datagrama. */
    arrive(OUR_IP, 4000, 7000, "");
    CHECK_EQ(socket_recvfrom(s, buf, sizeof(buf), 0, NULL), 0);
    CHECK_EQ(socket_recvfrom(s, buf, sizeof(buf), 0, NULL), -EAGAIN);

    /* Depois do close, a porta não tem mais dono: nada entra. */
    socket_close(s);
    arrive(OUR_IP, 4000, 7000, "tarde");
    s = open_bound(0, 7000);
    CHECK_EQ(drain(s), 0);
}

/* connect filtra; bind num endereço também. */
TEST(filters)
{
    reset();
    int c = open_bound(0, 7000);
    struct socket_address peer = { SERVER_IP, 53 };
    CHECK_EQ(socket_connect(c, &peer), PEACHOS_ALL_OK);
    arrive(OUR_IP, 54, 7000, "outra porta");
    CHECK_EQ(drain(c), 0);
    arrive(OUR_IP, 53, 7000, "do par");
    CHECK_EQ(drain(c), 1);
    CHECK_EQ(socket_sendto(c, "p", 1, NULL), 1);   /* destino padrão */
    CHECK_EQ(last_sent()[14 + 22] << 8 | last_sent()[14 + 23], 53);
    CHECK_EQ(socket_disconnect(c), PEACHOS_ALL_OK);
    arrive(OUR_IP, 54, 7000, "agora entra");
    CHECK_EQ(drain(c), 1);
    CHECK_EQ(socket_sendto(c, "p", 1, NULL), -EDESTADDRREQ);

    /* Broadcast chega em quem escuta "qualquer endereço"... */
    arrive(IP_BROADCAST, 67, 7000, "para todos");
    CHECK_EQ(drain(c), 1);
    /* ...mas não em quem se prendeu ao IP da placa. */
    socket_close(c);
    int only = open_bound(OUR_IP, 7000);
    arrive(IP_BROADCAST, 67, 7000, "para todos");
    CHECK_EQ(drain(only), 0);
    arrive(OUR_IP, 67, 7000, "para mim");
    CHECK_EQ(drain(only), 1);

    /* connect com broadcast também exige SO_BROADCAST. */
    struct socket_address all = { IP_BROADCAST, 67 };
    CHECK_EQ(socket_connect(only, &all), -EACCES);
}

/* Dois sockets da mesma máquina conversando pelo 127.0.0.1. */
TEST(loopback_conversation)
{
    reset();
    int server = open_bound(LOOPBACK, 7000);
    int client = socket_open(PEACHOS_SOCK_DGRAM, 0);
    int before = sent_count;

    CHECK_EQ(send_to(client, LOOPBACK, 7000, "ping"), 4);
    char buf[64];
    struct socket_address from;
    CHECK_EQ(read_text(server, buf, sizeof(buf), &from), 4);
    CHECK_STR(buf, "ping");
    CHECK(from.ip == LOOPBACK && from.port == socket_get(client)->local_port);

    CHECK_EQ(socket_sendto(server, "pong", 4, &from), 4);
    CHECK_EQ(read_text(client, buf, sizeof(buf), &from), 4);
    CHECK_STR(buf, "pong");
    CHECK(from.ip == LOOPBACK && from.port == 7000);

    /* Para o nosso IP também é loopback; o socket preso ao 127.0.0.1 não
     * recebe o que vai para 10.0.2.15. */
    CHECK_EQ(send_to(client, OUR_IP, 7000, "x"), 1);
    CHECK_EQ(drain(server), 0);
    int any = open_bound(0, 7001);
    CHECK_EQ(send_to(client, OUR_IP, 7001, "x"), 1);
    CHECK_EQ(read_text(any, buf, sizeof(buf), &from), 1);
    CHECK(from.ip == OUR_IP);
    CHECK_EQ(sent_count, before);   /* nada foi para o cabo */
}

int main(void)
{
    test_heap_reset();
    RUN(open_and_close);
    RUN(bind_rules);
    RUN(ephemeral_ports);
    RUN(sends_to_the_wire);
    RUN(send_errors);
    RUN(receives_from_the_wire);
    RUN(filters);
    RUN(loopback_conversation);
    socket_reset();
    return test_summary("socket");
}

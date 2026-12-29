/*
 * A pilha de rede (src/net: net.c, arp.c, dhcp.c) sobre uma placa de
 * mentira: os quadros enviados ficam guardados para conferir byte a byte, e
 * as respostas (do servidor DHCP, de um ARP, de um ping) são montadas aqui.
 * O checksum dos quadros montados e conferidos usa uma implementação
 * independente (ref_sum), não a da pilha.
 */

#include "tests/unit/test.h"
#include "tests/unit/stubs.h"
#include "net/net.h"
#include "status.h"
#include <string.h>

#define MAX_SENT 32

static uint8_t sent[MAX_SENT][ETH_FRAME_MAX];
static uint16_t sent_len[MAX_SENT];
static int sent_count;

static int fake_send(struct net_device* dev, const void* frame, uint16_t len)
{
    memcpy(sent[sent_count % MAX_SENT], frame, len);
    sent_len[sent_count % MAX_SENT] = len;
    sent_count++;
    return 0;
}

static struct net_device dev = {
    .name = "falsa",
    .mac = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 },
    .send = fake_send,
};

static const uint8_t server_mac[6] = { 0x52, 0x55, 0x0A, 0x00, 0x02, 0x02 };
static const uint8_t broadcast_mac[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
#define OUR_IP    ip_addr(10, 0, 2, 15)
#define SERVER_IP ip_addr(10, 0, 2, 2)

/* ---- referência independente ---------------------------------------------- */

static uint16_t ref_sum(const uint8_t* p, size_t n, uint32_t s)
{
    for (size_t i = 0; i + 1 < n; i += 2)
    {
        s += (uint32_t)p[i] << 8 | p[i + 1];
    }
    if (n & 1)
    {
        s += (uint32_t)p[n - 1] << 8;
    }
    while (s >> 16)
    {
        s = (s & 0xFFFF) + (s >> 16);
    }
    return (uint16_t)s;
}

/* Checksum pronto para gravar (bytes em ordem de rede). */
static void put_sum(uint8_t* field, const uint8_t* data, size_t n, uint32_t start)
{
    uint16_t c = (uint16_t)~ref_sum(data, n, start);
    field[0] = (uint8_t)(c >> 8);
    field[1] = (uint8_t)c;
}

static uint32_t pseudo_sum(const uint8_t* ip, uint16_t udp_len)
{
    uint8_t pseudo[12];
    memcpy(pseudo, ip + 12, 8);   /* origem e destino */
    pseudo[8] = 0;
    pseudo[9] = IP_PROTO_UDP;
    pseudo[10] = (uint8_t)(udp_len >> 8);
    pseudo[11] = (uint8_t)udp_len;
    return ref_sum(pseudo, 12, 0);
}

static bool ip_checksum_ok(const uint8_t* frame)
{
    return ref_sum(frame + 14, 20, 0) == 0xFFFF;
}

static bool udp_checksum_ok(const uint8_t* frame)
{
    const uint8_t* ip = frame + 14;
    const uint8_t* udp = ip + 20;
    uint16_t len = (uint16_t)(udp[4] << 8 | udp[5]);
    return ref_sum(udp, len, pseudo_sum(ip, len)) == 0xFFFF;
}

/* ---- montar quadros que "chegam" ------------------------------------------- */

static uint16_t build_ipv4(uint8_t* frame, const uint8_t dst_mac[6], const uint8_t src_mac[6], uint32_t src,
                           uint32_t dst, uint8_t proto, const uint8_t* payload, uint16_t len)
{
    memset(frame, 0, 14 + 20);
    memcpy(frame, dst_mac, 6);
    memcpy(frame + 6, src_mac, 6);
    frame[12] = 0x08;
    frame[13] = 0x00;
    uint8_t* ip = frame + 14;
    ip[0] = 0x45;
    uint16_t total = (uint16_t)(20 + len);
    ip[2] = (uint8_t)(total >> 8);
    ip[3] = (uint8_t)total;
    ip[8] = 64;
    ip[9] = proto;
    memcpy(ip + 12, &src, 4);
    memcpy(ip + 16, &dst, 4);
    put_sum(ip + 10, ip, 20, 0);
    memcpy(ip + 20, payload, len);
    return (uint16_t)(14 + total);
}

static uint16_t build_udp(uint8_t* frame, const uint8_t dst_mac[6], uint32_t src, uint32_t dst, uint16_t sport,
                          uint16_t dport, const uint8_t* data, uint16_t len)
{
    uint8_t udp[ETH_MTU];
    uint16_t udp_len = (uint16_t)(8 + len);
    memset(udp, 0, 8);
    udp[0] = (uint8_t)(sport >> 8);
    udp[1] = (uint8_t)sport;
    udp[2] = (uint8_t)(dport >> 8);
    udp[3] = (uint8_t)dport;
    udp[4] = (uint8_t)(udp_len >> 8);
    udp[5] = (uint8_t)udp_len;
    memcpy(udp + 8, data, len);
    uint16_t n = build_ipv4(frame, dst_mac, server_mac, src, dst, IP_PROTO_UDP, udp, udp_len);
    put_sum(frame + 14 + 20 + 6, frame + 14 + 20, udp_len, pseudo_sum(frame + 14, udp_len));
    return n;
}

/* Uma resposta do servidor DHCP (OFFER, ACK ou NAK). */
static uint16_t build_dhcp_reply(uint8_t* frame, uint32_t xid, uint8_t type, uint32_t yiaddr)
{
    uint8_t m[300];
    memset(m, 0, sizeof(m));
    m[0] = 2;   /* BOOTREPLY */
    m[1] = 1;
    m[2] = 6;
    memcpy(m + 4, &xid, 4);
    memcpy(m + 16, &yiaddr, 4);
    memcpy(m + 28, dev.mac, 6);
    m[236] = 0x63, m[237] = 0x82, m[238] = 0x53, m[239] = 0x63;
    uint8_t* o = m + 240;
    uint32_t mask = ip_addr(255, 255, 255, 0), router = SERVER_IP, dns = ip_addr(10, 0, 2, 3);
    uint32_t lease = 86400;
    uint8_t lease_be[4] = { (uint8_t)(lease >> 24), (uint8_t)(lease >> 16), (uint8_t)(lease >> 8), (uint8_t)lease };
    *o++ = 53, *o++ = 1, *o++ = type;
    *o++ = 54, *o++ = 4, memcpy(o, &router, 4), o += 4;
    *o++ = 1, *o++ = 4, memcpy(o, &mask, 4), o += 4;
    *o++ = 3, *o++ = 8, memcpy(o, &router, 4), memcpy(o + 4, &dns, 4), o += 8;   /* 2 roteadores */
    *o++ = 6, *o++ = 4, memcpy(o, &dns, 4), o += 4;
    *o++ = 51, *o++ = 4, memcpy(o, lease_be, 4), o += 4;
    *o++ = 0;   /* PAD no meio */
    *o++ = 255;
    return build_udp(frame, broadcast_mac, SERVER_IP, IP_BROADCAST, 67, 68, m, sizeof(m));
}

/* ---- ler o que foi enviado ---------------------------------------------- */

static const uint8_t* last_sent(void)
{
    return sent[(sent_count - 1) % MAX_SENT];
}

static uint32_t sent_xid(const uint8_t* frame)
{
    uint32_t xid;
    memcpy(&xid, frame + 14 + 20 + 8 + 4, 4);
    return xid;
}

/* Valor da opção DHCP @p code do quadro, ou NULL. */
static const uint8_t* dhcp_option(const uint8_t* frame, uint8_t code)
{
    const uint8_t* o = frame + 14 + 20 + 8 + 240;
    const uint8_t* end = frame + 14 + 20 + 8 + 548;
    while (o < end && *o != 255)
    {
        if (*o == 0)
        {
            o++;
            continue;
        }
        if (*o == code)
        {
            return o + 2;
        }
        o += 2 + o[1];
    }
    return NULL;
}

static void fresh(void)
{
    sent_count = 0;
    dev.link_up = true;
    net_init(&dev);
}

/* Faz o DHCP inteiro (DISCOVER, OFFER, REQUEST, ACK). */
static void configure(void)
{
    uint8_t frame[ETH_FRAME_MAX];
    fresh();
    net_tick(0);
    uint32_t xid = sent_xid(last_sent());
    net_receive(frame, build_dhcp_reply(frame, xid, 2, OUR_IP));
    net_receive(frame, build_dhcp_reply(frame, xid, 5, OUR_IP));
}

/* ---- testes --------------------------------------------------------------- */

TEST(checksum)
{
    /* O exemplo da RFC 1071: soma 0xddf2, checksum 0x220d. */
    const uint8_t data[] = { 0x00, 0x01, 0xF2, 0x03, 0xF4, 0xF5, 0xF6, 0xF7 };
    uint16_t c = net_checksum(data, sizeof(data));
    CHECK_EQ(((const uint8_t*)&c)[0], 0x22);
    CHECK_EQ(((const uint8_t*)&c)[1], 0x0D);
    const uint8_t odd[] = { 0x01, 0x02, 0x03 };   /* tamanho ímpar: completa com 0 */
    uint16_t o = net_checksum(odd, 3);
    CHECK_EQ(((const uint8_t*)&o)[0], (uint8_t)(~0x0402 >> 8));
    CHECK_EQ(((const uint8_t*)&o)[1], (uint8_t)~0x0402);

    char ip[16], mac[18];
    net_format_ip(ip_addr(10, 0, 2, 15), ip);
    CHECK_STR(ip, "10.0.2.15");
    net_format_mac(server_mac, mac);
    CHECK_STR(mac, "52:55:0a:00:02:02");
    CHECK_EQ(net_prefix_length(ip_addr(255, 255, 255, 0)), 24);
    CHECK_EQ(net_prefix_length(ip_addr(255, 255, 0, 0)), 16);
    CHECK_EQ(net_prefix_length(0), 0);
    CHECK_EQ(net_prefix_length(IP_BROADCAST), 32);
}

TEST(dhcp_discover)
{
    fresh();
    CHECK_EQ(sent_count, 0);
    net_tick(0);
    CHECK_EQ(sent_count, 1);
    const uint8_t* f = last_sent();
    CHECK_EQ(sent_len[0], 14 + 20 + 8 + 548);
    CHECK(memcmp(f, broadcast_mac, 6) == 0);
    CHECK(memcmp(f + 6, dev.mac, 6) == 0);
    CHECK(f[12] == 0x08 && f[13] == 0x00);
    const uint8_t* ip = f + 14;
    uint32_t src, dst;
    memcpy(&src, ip + 12, 4);
    memcpy(&dst, ip + 16, 4);
    CHECK(ip[0] == 0x45 && ip[9] == IP_PROTO_UDP);
    CHECK_EQ(src, 0);                 /* ainda sem endereço */
    CHECK_EQ(dst, IP_BROADCAST);
    CHECK(ip_checksum_ok(f));
    CHECK(udp_checksum_ok(f));
    const uint8_t* udp = ip + 20;
    CHECK(udp[1] == 68 && udp[3] == 67);
    const uint8_t* m = udp + 8;
    CHECK_EQ(m[0], 1);                /* BOOTREQUEST */
    CHECK(m[10] == 0x80);             /* "responda por broadcast" */
    CHECK(memcmp(m + 28, dev.mac, 6) == 0);
    CHECK(m[236] == 0x63 && m[237] == 0x82 && m[238] == 0x53 && m[239] == 0x63);
    const uint8_t* type = dhcp_option(f, 53);
    CHECK(type && *type == 1);        /* DISCOVER */
    CHECK(dhcp_option(f, 55) != NULL);
    CHECK(!net_config()->configured);
}

/* Com o link caído (a placa ainda negociando), o DHCP espera: o que fosse
 * mandado antes se perderia. */
TEST(dhcp_waits_for_link)
{
    fresh();
    dev.link_up = false;
    net_tick(0);
    net_tick(5000);
    CHECK_EQ(sent_count, 0);
    dev.link_up = true;
    net_tick(5500);
    CHECK_EQ(sent_count, 1);
    CHECK(*dhcp_option(last_sent(), 53) == 1);
}

/* Sem resposta: repete, esperando 1, 2, 4, 8, 8 s. */
TEST(dhcp_retransmits_with_backoff)
{
    fresh();
    net_tick(0);
    uint32_t xid = sent_xid(last_sent());
    const uint32_t ticks[] = { 999, 1000, 2999, 3000, 6999, 7000, 14999, 15000, 22999, 23000 };
    const int expected[] = { 1, 2, 2, 3, 3, 4, 4, 5, 5, 6 };
    for (size_t i = 0; i < sizeof(ticks) / sizeof(ticks[0]); i++)
    {
        net_tick(ticks[i]);
        CHECK_EQ(sent_count, expected[i]);
    }
    CHECK_EQ(sent_xid(last_sent()), xid);   /* a mesma transação */
}

TEST(dhcp_handshake)
{
    uint8_t frame[ETH_FRAME_MAX];
    fresh();
    net_tick(0);
    uint32_t xid = sent_xid(last_sent());

    net_receive(frame, build_dhcp_reply(frame, xid + 1, 2, OUR_IP));   /* outro xid */
    CHECK_EQ(sent_count, 1);
    uint16_t n = build_dhcp_reply(frame, xid, 2, OUR_IP);
    frame[n - 1] ^= 0xFF;   /* corrompido: o checksum do UDP não fecha */
    net_receive(frame, n);
    CHECK_EQ(sent_count, 1);

    net_receive(frame, build_dhcp_reply(frame, xid, 2, OUR_IP));       /* OFFER */
    CHECK_EQ(sent_count, 2);
    const uint8_t* req = last_sent();
    CHECK(dhcp_option(req, 53) && *dhcp_option(req, 53) == 3);        /* REQUEST */
    uint32_t requested, server;
    memcpy(&requested, dhcp_option(req, 50), 4);
    memcpy(&server, dhcp_option(req, 54), 4);
    CHECK_EQ(requested, OUR_IP);
    CHECK_EQ(server, SERVER_IP);
    CHECK(udp_checksum_ok(req) && ip_checksum_ok(req));

    net_announce_when_configured(true);
    stub_kprintf_last[0] = '\0';
    net_receive(frame, build_dhcp_reply(frame, xid, 5, OUR_IP));       /* ACK */
    const struct net_config* c = net_config();
    CHECK(c->configured);
    CHECK_EQ(c->ip, OUR_IP);
    CHECK_EQ(c->netmask, ip_addr(255, 255, 255, 0));
    CHECK_EQ(c->gateway, SERVER_IP);         /* o primeiro de dois roteadores */
    CHECK_EQ(c->dns, ip_addr(10, 0, 2, 3));
    CHECK_EQ(c->lease_seconds, 86400);
    CHECK(strstr(stub_kprintf_last, "[rede] 10.0.2.15/24, gateway 10.0.2.2 (DHCP)") != NULL);

    net_tick(100000);
    CHECK_EQ(sent_count, 2);                 /* configurado: nada de retransmitir */
}

TEST(dhcp_nak_starts_over)
{
    uint8_t frame[ETH_FRAME_MAX];
    fresh();
    net_tick(0);
    uint32_t xid = sent_xid(last_sent());
    net_receive(frame, build_dhcp_reply(frame, xid, 2, OUR_IP));
    net_receive(frame, build_dhcp_reply(frame, xid, 6, 0));           /* NAK */
    CHECK_EQ(sent_count, 3);
    CHECK(*dhcp_option(last_sent(), 53) == 1);                         /* DISCOVER de novo */
    CHECK(!net_config()->configured);
}

TEST(arp_resolves_and_queues)
{
    uint8_t frame[ETH_FRAME_MAX];
    configure();
    int before = sent_count;
    CHECK_EQ(net_send_udp(4000, SERVER_IP, 9, "oi", 2), PEACHOS_ALL_OK);
    CHECK_EQ(sent_count, before + 1);
    const uint8_t* arp = last_sent();
    CHECK(memcmp(arp, broadcast_mac, 6) == 0 && arp[12] == 0x08 && arp[13] == 0x06);
    CHECK(arp[14 + 7] == 1);                              /* pedido */
    uint32_t spa, tpa;
    memcpy(&spa, arp + 14 + 14, 4);
    memcpy(&tpa, arp + 14 + 24, 4);
    CHECK_EQ(spa, OUR_IP);
    CHECK_EQ(tpa, SERVER_IP);

    /* A resposta chega: o datagrama que esperava sai, para o MAC certo. */
    memset(frame, 0, 42);
    memcpy(frame, dev.mac, 6);
    memcpy(frame + 6, server_mac, 6);
    frame[12] = 0x08, frame[13] = 0x06;
    uint8_t* p = frame + 14;
    p[1] = 1, p[2] = 0x08, p[3] = 0x00, p[4] = 6, p[5] = 4, p[7] = 2;
    memcpy(p + 8, server_mac, 6);
    memcpy(p + 14, (uint32_t[]){ SERVER_IP }, 4);
    memcpy(p + 18, dev.mac, 6);
    memcpy(p + 24, (uint32_t[]){ OUR_IP }, 4);
    net_receive(frame, 42);
    CHECK_EQ(sent_count, before + 2);
    const uint8_t* udp = last_sent();
    CHECK(memcmp(udp, server_mac, 6) == 0);
    CHECK(ip_checksum_ok(udp) && udp_checksum_ok(udp));
    CHECK(memcmp(udp + 14 + 28, "oi", 2) == 0);

    /* Já no cache: direto. Fora da rede: pelo gateway. */
    CHECK_EQ(net_send_udp(4000, SERVER_IP, 9, "x", 1), PEACHOS_ALL_OK);
    CHECK_EQ(sent_count, before + 3);
    CHECK_EQ(net_send_udp(4000, ip_addr(8, 8, 8, 8), 53, "x", 1), PEACHOS_ALL_OK);
    CHECK_EQ(sent_count, before + 4);
    uint32_t dst;
    memcpy(&dst, last_sent() + 14 + 16, 4);
    CHECK(memcmp(last_sent(), server_mac, 6) == 0 && dst == ip_addr(8, 8, 8, 8));

    /* Ninguém responde: o pendente expira e uma resposta atrasada não o envia. */
    CHECK_EQ(net_send_udp(4000, ip_addr(10, 0, 2, 9), 9, "x", 1), PEACHOS_ALL_OK);
    CHECK_EQ(sent_count, before + 5);                      /* o pedido de ARP */
    net_tick(net_now() + 3000);
    memcpy(p + 14, (uint32_t[]){ ip_addr(10, 0, 2, 9) }, 4);
    net_receive(frame, 42);
    CHECK_EQ(sent_count, before + 5);
}

TEST(arp_answers_for_us)
{
    uint8_t frame[42];
    configure();
    int before = sent_count;
    const uint8_t asker[6] = { 0x02, 0, 0, 0, 0, 0x77 };
    memset(frame, 0, sizeof(frame));
    memcpy(frame, broadcast_mac, 6);
    memcpy(frame + 6, asker, 6);
    frame[12] = 0x08, frame[13] = 0x06;
    uint8_t* p = frame + 14;
    p[1] = 1, p[2] = 0x08, p[3] = 0x00, p[4] = 6, p[5] = 4, p[7] = 1;   /* pedido */
    memcpy(p + 8, asker, 6);
    memcpy(p + 14, (uint32_t[]){ ip_addr(10, 0, 2, 77) }, 4);
    memcpy(p + 24, (uint32_t[]){ OUR_IP }, 4);
    net_receive(frame, sizeof(frame));
    CHECK_EQ(sent_count, before + 1);
    const uint8_t* r = last_sent();
    CHECK(memcmp(r, asker, 6) == 0 && r[14 + 7] == 2);   /* resposta, direto para quem perguntou */
    CHECK(memcmp(r + 14 + 8, dev.mac, 6) == 0);
    uint8_t mac[6];
    CHECK(arp_lookup(ip_addr(10, 0, 2, 77), mac) && memcmp(mac, asker, 6) == 0);   /* aprendeu */

    memcpy(p + 24, (uint32_t[]){ ip_addr(10, 0, 2, 99) }, 4);   /* pergunta por outro */
    net_receive(frame, sizeof(frame));
    CHECK_EQ(sent_count, before + 1);
}

TEST(answers_ping)
{
    uint8_t frame[ETH_FRAME_MAX];
    configure();
    uint8_t arp_reply[42] = { 0 };   /* ensina o MAC do servidor */
    memcpy(arp_reply, dev.mac, 6);
    memcpy(arp_reply + 6, server_mac, 6);
    arp_reply[12] = 0x08, arp_reply[13] = 0x06;
    uint8_t* p = arp_reply + 14;
    p[1] = 1, p[2] = 0x08, p[4] = 6, p[5] = 4, p[7] = 2;
    memcpy(p + 8, server_mac, 6);
    memcpy(p + 14, (uint32_t[]){ SERVER_IP }, 4);
    net_receive(arp_reply, 42);

    uint8_t icmp[12] = { 8, 0, 0, 0, 0x00, 0x07, 0x00, 0x01, 'p', 'i', 'n', 'g' };
    put_sum(icmp + 2, icmp, sizeof(icmp), 0);
    int before = sent_count;
    net_receive(frame, build_ipv4(frame, dev.mac, server_mac, SERVER_IP, OUR_IP, IP_PROTO_ICMP, icmp, 12));
    CHECK_EQ(sent_count, before + 1);
    const uint8_t* r = last_sent();
    const uint8_t* ip = r + 14;
    uint32_t src, dst;
    memcpy(&src, ip + 12, 4);
    memcpy(&dst, ip + 16, 4);
    CHECK(memcmp(r, server_mac, 6) == 0 && ip[9] == IP_PROTO_ICMP);
    CHECK(src == OUR_IP && dst == SERVER_IP);
    CHECK(ip_checksum_ok(r));
    CHECK(ip[20] == 0);                                         /* resposta de eco */
    CHECK(memcmp(ip + 24, icmp + 4, 8) == 0);                   /* mesmo id, seq e dados */
    CHECK(ref_sum(ip + 20, 12, 0) == 0xFFFF);

    icmp[11] ^= 1;   /* checksum errado: ignorado */
    net_receive(frame, build_ipv4(frame, dev.mac, server_mac, SERVER_IP, OUR_IP, IP_PROTO_ICMP, icmp, 12));
    CHECK_EQ(sent_count, before + 1);
}

static int udp_received;
static char udp_data[64];
static void on_udp(uint32_t src_ip, uint16_t src_port, const uint8_t* data, uint16_t len)
{
    udp_received++;
    memcpy(udp_data, data, len < sizeof(udp_data) - 1 ? len : sizeof(udp_data) - 1);
    udp_data[len < sizeof(udp_data) - 1 ? len : sizeof(udp_data) - 1] = '\0';
}

/* Quadros que não são para nós, cortados ou corrompidos não passam. */
TEST(ignores_what_it_should)
{
    uint8_t frame[ETH_FRAME_MAX];
    configure();
    udp_received = 0;
    CHECK_EQ(net_udp_bind(7000, on_udp), PEACHOS_ALL_OK);
    CHECK_EQ(net_udp_bind(7000, on_udp), -EISTKN);

    uint16_t n = build_udp(frame, dev.mac, SERVER_IP, OUR_IP, 9, 7000, (const uint8_t*)"ola", 3);
    net_receive(frame, n);
    CHECK_EQ(udp_received, 1);
    CHECK_STR(udp_data, "ola");

    const uint8_t other[6] = { 0x02, 1, 2, 3, 4, 5 };
    n = build_udp(frame, other, SERVER_IP, OUR_IP, 9, 7000, (const uint8_t*)"x", 1);
    net_receive(frame, n);                                   /* outro MAC */
    n = build_udp(frame, dev.mac, SERVER_IP, ip_addr(10, 0, 2, 50), 9, 7000, (const uint8_t*)"x", 1);
    net_receive(frame, n);                                   /* outro IP */
    n = build_udp(frame, dev.mac, SERVER_IP, OUR_IP, 9, 7001, (const uint8_t*)"x", 1);
    net_receive(frame, n);                                   /* porta sem ninguém */
    n = build_udp(frame, dev.mac, SERVER_IP, OUR_IP, 9, 7000, (const uint8_t*)"x", 1);
    net_receive(frame, 10);                                  /* cortado no Ethernet */
    net_receive(frame, 30);                                  /* cortado no IP */
    net_receive(frame, (uint16_t)(n - 1));                   /* total_len maior que o quadro */
    frame[14 + 10] ^= 1;
    net_receive(frame, n);                                   /* checksum do IP errado */
    frame[14 + 10] ^= 1;
    frame[14 + 6] |= 0x20;                                   /* "mais fragmentos" */
    frame[14 + 10] = frame[14 + 11] = 0;
    put_sum(frame + 14 + 10, frame + 14, 20, 0);
    net_receive(frame, n);
    CHECK_EQ(udp_received, 1);

    /* O UDP diz ter mais bytes do que chegaram: ler isso passaria do fim do
     * pacote. Sem checksum (0, permitido no IPv4), só o tamanho o barra. */
    n = build_udp(frame, dev.mac, SERVER_IP, OUR_IP, 9, 7000, (const uint8_t*)"x", 1);
    frame[14 + 20 + 5] += 10;                               /* length */
    frame[14 + 20 + 6] = frame[14 + 20 + 7] = 0;            /* sem checksum */
    net_receive(frame, n);
    CHECK_EQ(udp_received, 1);
    frame[14 + 20 + 5] -= 10;                               /* o mesmo, certo: passa */
    net_receive(frame, n);
    CHECK_EQ(udp_received, 2);

    net_udp_unbind(7000);
    n = build_udp(frame, dev.mac, SERVER_IP, OUR_IP, 9, 7000, (const uint8_t*)"x", 1);
    net_receive(frame, n);
    CHECK_EQ(udp_received, 2);
}

TEST(send_errors)
{
    fresh();
    CHECK_EQ(net_send_udp(1, SERVER_IP, 9, "x", 1), -EIO);           /* sem endereço, só broadcast */
    static uint8_t big[ETH_MTU];
    configure();
    CHECK_EQ(net_send_ipv4(SERVER_IP, IP_PROTO_UDP, big, ETH_MTU), -EINVARG);   /* não fragmenta */
}

int main(void)
{
    test_heap_reset();
    RUN(checksum);
    RUN(dhcp_discover);
    RUN(dhcp_waits_for_link);
    RUN(dhcp_retransmits_with_backoff);
    RUN(dhcp_handshake);
    RUN(dhcp_nak_starts_over);
    RUN(arp_resolves_and_queues);
    RUN(arp_answers_for_us);
    RUN(answers_ping);
    RUN(ignores_what_it_should);
    RUN(send_errors);
    return test_summary("net");
}

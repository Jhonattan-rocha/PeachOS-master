#ifndef PEACHOS_TEST_NET_FIXTURES_H
#define PEACHOS_TEST_NET_FIXTURES_H

/*
 * Uma placa de mentira e quadros montados à mão, para os testes da pilha
 * de rede (test_net.c) e dos sockets (test_socket.c).
 *
 * Os quadros enviados ficam guardados para conferir byte a byte. O
 * checksum dos quadros montados e conferidos usa uma implementação
 * independente (ref_sum), não a da pilha.
 */

#include "net/net.h"
#include <stdbool.h>
#include <string.h>

#define MAX_SENT 32

static uint8_t sent[MAX_SENT][ETH_FRAME_MAX];
static uint16_t sent_len[MAX_SENT];
static int sent_count;

static inline int fake_send(struct net_device* dev, const void* frame, uint16_t len)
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

static const uint8_t server_mac[6] __attribute__((unused)) = { 0x52, 0x55, 0x0A, 0x00, 0x02, 0x02 };
static const uint8_t broadcast_mac[6] __attribute__((unused)) = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
#define OUR_IP    ip_addr(10, 0, 2, 15)
#define SERVER_IP ip_addr(10, 0, 2, 2)

/* ---- referência independente ---------------------------------------------- */

static inline uint16_t ref_sum(const uint8_t* p, size_t n, uint32_t s)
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
static inline void put_sum(uint8_t* field, const uint8_t* data, size_t n, uint32_t start)
{
    uint16_t c = (uint16_t)~ref_sum(data, n, start);
    field[0] = (uint8_t)(c >> 8);
    field[1] = (uint8_t)c;
}

static inline uint32_t pseudo_sum(const uint8_t* ip, uint16_t udp_len)
{
    uint8_t pseudo[12];
    memcpy(pseudo, ip + 12, 8);   /* origem e destino */
    pseudo[8] = 0;
    pseudo[9] = IP_PROTO_UDP;
    pseudo[10] = (uint8_t)(udp_len >> 8);
    pseudo[11] = (uint8_t)udp_len;
    return ref_sum(pseudo, 12, 0);
}

static inline bool ip_checksum_ok(const uint8_t* frame)
{
    return ref_sum(frame + 14, 20, 0) == 0xFFFF;
}

static inline bool udp_checksum_ok(const uint8_t* frame)
{
    const uint8_t* ip = frame + 14;
    const uint8_t* udp = ip + 20;
    uint16_t len = (uint16_t)(udp[4] << 8 | udp[5]);
    return ref_sum(udp, len, pseudo_sum(ip, len)) == 0xFFFF;
}

/* ---- montar quadros que "chegam" ------------------------------------------- */

static inline uint16_t build_ipv4(uint8_t* frame, const uint8_t dst_mac[6], const uint8_t src_mac[6], uint32_t src,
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

static inline uint16_t build_udp(uint8_t* frame, const uint8_t dst_mac[6], uint32_t src, uint32_t dst, uint16_t sport,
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
static inline uint16_t build_dhcp_reply(uint8_t* frame, uint32_t xid, uint8_t type, uint32_t yiaddr)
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

static inline const uint8_t* last_sent(void)
{
    return sent[(sent_count - 1) % MAX_SENT];
}

static inline uint32_t sent_xid(const uint8_t* frame)
{
    uint32_t xid;
    memcpy(&xid, frame + 14 + 20 + 8 + 4, 4);
    return xid;
}

/* Valor da opção DHCP @p code do quadro, ou NULL. */
static inline const uint8_t* dhcp_option(const uint8_t* frame, uint8_t code)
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

static inline void fresh(void)
{
    sent_count = 0;
    dev.link_up = true;
    net_init(&dev);
}

/* Faz o DHCP inteiro (DISCOVER, OFFER, REQUEST, ACK). */
static inline void configure(void)
{
    uint8_t frame[ETH_FRAME_MAX];
    fresh();
    net_tick(0);
    uint32_t xid = sent_xid(last_sent());
    net_receive(frame, build_dhcp_reply(frame, xid, 2, OUR_IP));
    net_receive(frame, build_dhcp_reply(frame, xid, 5, OUR_IP));
}

#endif

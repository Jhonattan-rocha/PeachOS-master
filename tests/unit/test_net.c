/*
 * A pilha de rede (src/net: net.c, arp.c, dhcp.c) sobre uma placa de
 * mentira (net_fixtures.h): os quadros enviados ficam guardados para
 * conferir byte a byte, e as respostas (do servidor DHCP, de um ARP, de um
 * ping) são montadas à mão.
 */

#include "tests/unit/test.h"
#include "tests/unit/stubs.h"
#include "net/net.h"
#include "status.h"
#include <string.h>

#include "tests/unit/net_fixtures.h"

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
static struct net_udp_datagram udp_last;
static void* udp_context;
static void on_udp(void* context, const struct net_udp_datagram* d)
{
    udp_received++;
    udp_last = *d;
    udp_context = context;
    uint16_t n = d->len < sizeof(udp_data) - 1 ? d->len : sizeof(udp_data) - 1;
    memcpy(udp_data, d->data, n);
    udp_data[n] = '\0';
}

/* Quadros que não são para nós, cortados ou corrompidos não passam. */
TEST(ignores_what_it_should)
{
    uint8_t frame[ETH_FRAME_MAX];
    configure();
    udp_received = 0;
    int context;
    CHECK_EQ(net_udp_bind(7000, on_udp, &context), PEACHOS_ALL_OK);
    CHECK_EQ(net_udp_bind(7000, on_udp, NULL), -EADDRINUSE);
    CHECK_EQ(net_udp_bind(0, on_udp, NULL), -EINVARG);
    CHECK(net_udp_port_in_use(7000) && !net_udp_port_in_use(7001));

    uint16_t n = build_udp(frame, dev.mac, SERVER_IP, OUR_IP, 9, 7000, (const uint8_t*)"ola", 3);
    net_receive(frame, n);
    CHECK_EQ(udp_received, 1);
    CHECK_STR(udp_data, "ola");
    CHECK(udp_context == &context);
    CHECK(udp_last.src_ip == SERVER_IP && udp_last.dst_ip == OUR_IP);
    CHECK_EQ(udp_last.src_port, 9);
    CHECK_EQ(udp_last.dst_port, 7000);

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

    /* 127.x.x.x vindo do cabo é falsificado: só o loopback produz isso. */
    n = build_udp(frame, dev.mac, ip_addr(127, 0, 0, 1), OUR_IP, 9, 7000, (const uint8_t*)"x", 1);
    net_receive(frame, n);
    n = build_udp(frame, dev.mac, SERVER_IP, ip_addr(127, 0, 0, 1), 9, 7000, (const uint8_t*)"x", 1);
    net_receive(frame, n);
    CHECK_EQ(udp_received, 2);

    net_udp_unbind(7000);
    n = build_udp(frame, dev.mac, SERVER_IP, OUR_IP, 9, 7000, (const uint8_t*)"x", 1);
    net_receive(frame, n);
    CHECK_EQ(udp_received, 2);
}

/* 127.0.0.0/8 e o nosso IP não saem pela placa: voltam para a entrada. */
TEST(loopback)
{
    configure();
    int before = sent_count;
    udp_received = 0;
    CHECK_EQ(net_udp_bind(7000, on_udp, NULL), PEACHOS_ALL_OK);

    CHECK_EQ(net_send_udp(5000, ip_addr(127, 0, 0, 1), 7000, "eu", 2), PEACHOS_ALL_OK);
    CHECK_EQ(udp_received, 1);
    CHECK_STR(udp_data, "eu");
    CHECK(udp_last.src_ip == ip_addr(127, 0, 0, 1) && udp_last.dst_ip == ip_addr(127, 0, 0, 1));
    CHECK_EQ(udp_last.src_port, 5000);

    CHECK_EQ(net_send_udp(5000, ip_addr(127, 1, 2, 3), 7000, "x", 1), PEACHOS_ALL_OK);   /* todo o /8 */
    CHECK(udp_last.dst_ip == ip_addr(127, 1, 2, 3));

    CHECK_EQ(net_send_udp(5000, OUR_IP, 7000, "ip", 2), PEACHOS_ALL_OK);   /* o nosso IP */
    CHECK_EQ(udp_received, 3);
    CHECK(udp_last.src_ip == OUR_IP && udp_last.dst_ip == OUR_IP);

    /* Origem explícita (um socket preso ao nosso IP falando com 127.0.0.1). */
    CHECK_EQ(net_send_udp_from(OUR_IP, 5000, ip_addr(127, 0, 0, 1), 7000, "o", 1), PEACHOS_ALL_OK);
    CHECK(udp_last.src_ip == OUR_IP);

    /* Um ping para nós mesmos: a resposta também volta pelo loopback (e é
     * ignorada, porque é uma resposta). Nada disso vai para o cabo. */
    uint8_t icmp[12] = { 8, 0, 0, 0, 0, 1, 0, 1, 'p', 'i', 'n', 'g' };
    put_sum(icmp + 2, icmp, sizeof(icmp), 0);
    CHECK_EQ(net_send_ipv4(ip_addr(127, 0, 0, 1), IP_PROTO_ICMP, icmp, sizeof(icmp)), PEACHOS_ALL_OK);
    CHECK_EQ(sent_count, before);
    CHECK_EQ(net_stats()->tx_packets, (uint32_t)before);
    net_udp_unbind(7000);
}

/* O loopback funciona até sem placa, como o "lo" do Linux. */
TEST(loopback_without_device)
{
    net_init(NULL);
    udp_received = 0;
    CHECK_EQ(net_udp_bind(7000, on_udp, NULL), PEACHOS_ALL_OK);
    CHECK_EQ(net_send_udp(5000, ip_addr(127, 0, 0, 1), 7000, "so", 2), PEACHOS_ALL_OK);
    CHECK_EQ(udp_received, 1);
    CHECK_EQ(net_send_udp(5000, SERVER_IP, 7000, "x", 1), -ENETUNREACH);
    net_receive("qualquer coisa", 14);   /* sem placa, nada entra */
    net_tick(1000);                      /* nem o DHCP começa */
    CHECK_EQ(udp_received, 1);
    CHECK_EQ(net_stats()->rx_packets, 0u);
    net_udp_unbind(7000);
}

/* O que a placa recebeu e enviou (ifconfig). */
TEST(stats)
{
    uint8_t frame[ETH_FRAME_MAX];
    configure();   /* DISCOVER, OFFER, REQUEST, ACK */
    CHECK_EQ(net_stats()->tx_packets, 2u);
    CHECK_EQ(net_stats()->rx_packets, 2u);
    uint32_t rx_bytes = net_stats()->rx_bytes;
    uint16_t n = build_udp(frame, dev.mac, SERVER_IP, OUR_IP, 9, 7000, (const uint8_t*)"x", 1);
    net_receive(frame, n);   /* conta mesmo sem ninguém na porta */
    CHECK_EQ(net_stats()->rx_packets, 3u);
    CHECK_EQ(net_stats()->rx_bytes, rx_bytes + n);
    CHECK_EQ(net_stats()->tx_bytes, (uint32_t)(sent_len[0] + sent_len[1]));
}

TEST(send_errors)
{
    fresh();
    CHECK_EQ(net_send_udp(1, SERVER_IP, 9, "x", 1), -ENETUNREACH);   /* sem endereço, só broadcast */
    static uint8_t big[ETH_MTU];
    configure();
    CHECK_EQ(net_send_ipv4(SERVER_IP, IP_PROTO_UDP, big, ETH_MTU), -EMSGSIZE);   /* não fragmenta */
    CHECK_EQ(net_send_udp(1, SERVER_IP, 9, big, UDP_PAYLOAD_MAX + 1), -EMSGSIZE);
    CHECK_EQ(net_send_udp(1, 0, 9, "x", 1), -EINVARG);                          /* 0.0.0.0 */
    CHECK_EQ(net_send_udp(1, ip_addr(224, 0, 0, 1), 9, "x", 1), -EINVARG);      /* multicast */

    /* Quatro destinos sem resposta de ARP enchem a fila; o quinto espera. */
    for (int i = 0; i < 4; i++)
    {
        CHECK_EQ(net_send_udp(1, ip_addr(10, 0, 2, (uint8_t)(100 + i)), 9, "x", 1), PEACHOS_ALL_OK);
    }
    CHECK_EQ(net_send_udp(1, ip_addr(10, 0, 2, 104), 9, "x", 1), -EAGAIN);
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
    RUN(loopback);
    RUN(loopback_without_device);
    RUN(stats);
    RUN(send_errors);
    return test_summary("net");
}

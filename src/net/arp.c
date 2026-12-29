/*
 * ARP: "quem tem o IP 10.0.2.2? Responda para 10.0.2.15". O IP diz para
 * onde o pacote vai; o Ethernet só entrega para um MAC. O ARP liga os dois.
 *
 *   cache     os últimos IP → MAC aprendidos (de respostas, e também de
 *             pedidos: quem pergunta por nós diz o próprio MAC)
 *   pendentes o pacote que esperava o MAC; enviado quando a resposta chega,
 *             descartado depois de ARP_PENDING_MS (quem enviou tenta de novo)
 */

#include "net/net.h"
#include "lib/string.h"
#include "status.h"

#define ARP_CACHE       16
#define ARP_PENDING     4
#define ARP_PENDING_MS  3000

#define ARP_REQUEST 1
#define ARP_REPLY   2

static struct
{
    uint32_t ip;
    uint8_t mac[ETH_ALEN];
} cache[ARP_CACHE];
static int cache_next;   /* cheio: troca a entrada mais antiga */

static struct
{
    bool used;
    uint32_t ip;
    uint32_t since;
    uint16_t len;
    uint8_t frame[ETH_FRAME_MAX];
} pending[ARP_PENDING];

void arp_reset(void)
{
    memset(cache, 0, sizeof(cache));
    memset(pending, 0, sizeof(pending));
    cache_next = 0;
}

bool arp_lookup(uint32_t ip, uint8_t mac[ETH_ALEN])
{
    for (int i = 0; i < ARP_CACHE; i++)
    {
        if (cache[i].ip && cache[i].ip == ip)
        {
            memcpy(mac, cache[i].mac, ETH_ALEN);
            return true;
        }
    }
    return false;
}

static void learn(uint32_t ip, const uint8_t mac[ETH_ALEN])
{
    if (!ip)
    {
        return;
    }
    for (int i = 0; i < ARP_CACHE; i++)
    {
        if (cache[i].ip == ip)
        {
            memcpy(cache[i].mac, mac, ETH_ALEN);
            return;
        }
    }
    cache[cache_next].ip = ip;
    memcpy(cache[cache_next].mac, mac, ETH_ALEN);
    cache_next = (cache_next + 1) % ARP_CACHE;
}

static void send_arp(uint16_t oper, const uint8_t dst_mac[ETH_ALEN], const uint8_t tha[ETH_ALEN],
                     uint32_t tpa)
{
    struct net_device* dev = net_device();
    uint8_t frame[ETH_HEADER + sizeof(struct arp_packet)];
    struct eth_header* eth = (struct eth_header*)frame;
    struct arp_packet* p = (struct arp_packet*)(frame + ETH_HEADER);
    memcpy(eth->dst, dst_mac, ETH_ALEN);
    memcpy(eth->src, dev->mac, ETH_ALEN);
    eth->type = net_htons(ETH_TYPE_ARP);
    p->htype = net_htons(1);
    p->ptype = net_htons(ETH_TYPE_IPV4);
    p->hlen = ETH_ALEN;
    p->plen = 4;
    p->oper = net_htons(oper);
    memcpy(p->sha, dev->mac, ETH_ALEN);
    p->spa = net_config()->ip;
    memcpy(p->tha, tha, ETH_ALEN);
    p->tpa = tpa;
    dev->send(dev, frame, sizeof(frame));
}

void arp_request(uint32_t ip)
{
    static const uint8_t broadcast[ETH_ALEN] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    static const uint8_t unknown[ETH_ALEN] = { 0 };
    send_arp(ARP_REQUEST, broadcast, unknown, ip);
}

/* Envia o que esperava por este IP. */
static void flush(uint32_t ip, const uint8_t mac[ETH_ALEN])
{
    struct net_device* dev = net_device();
    for (int i = 0; i < ARP_PENDING; i++)
    {
        if (pending[i].used && pending[i].ip == ip)
        {
            memcpy(((struct eth_header*)pending[i].frame)->dst, mac, ETH_ALEN);
            dev->send(dev, pending[i].frame, pending[i].len);
            pending[i].used = false;
        }
    }
}

void arp_receive(const struct arp_packet* p)
{
    if (net_ntohs(p->htype) != 1 || net_ntohs(p->ptype) != ETH_TYPE_IPV4 || p->hlen != ETH_ALEN ||
        p->plen != 4)
    {
        return;
    }
    const struct net_config* config = net_config();
    uint16_t oper = net_ntohs(p->oper);
    bool for_us = config->configured && p->tpa == config->ip;

    /* Quem pergunta por nós diz quem é: aprende já (vamos responder a ele). */
    if (oper == ARP_REPLY || (oper == ARP_REQUEST && for_us))
    {
        learn(p->spa, p->sha);
        flush(p->spa, p->sha);
    }
    if (oper == ARP_REQUEST && for_us)
    {
        send_arp(ARP_REPLY, p->sha, p->sha, p->spa);
    }
}

int arp_queue(uint32_t next_hop, const uint8_t* frame, uint16_t len, uint32_t now_ms)
{
    int slot = -1;
    bool asked = false;
    for (int i = 0; i < ARP_PENDING; i++)
    {
        if (pending[i].used && pending[i].ip == next_hop)
        {
            asked = true;   /* o pedido já saiu: só espera */
        }
        if (!pending[i].used && slot < 0)
        {
            slot = i;
        }
    }
    if (slot < 0)
    {
        return -ENOMEM;   /* fila cheia: quem enviou tenta de novo */
    }
    pending[slot].used = true;
    pending[slot].ip = next_hop;
    pending[slot].since = now_ms;
    pending[slot].len = len;
    memcpy(pending[slot].frame, frame, len);
    if (!asked)
    {
        arp_request(next_hop);
    }
    return PEACHOS_ALL_OK;
}

void arp_tick(uint32_t now_ms)
{
    for (int i = 0; i < ARP_PENDING; i++)
    {
        if (pending[i].used && now_ms - pending[i].since >= ARP_PENDING_MS)
        {
            pending[i].used = false;   /* ninguém respondeu */
        }
    }
}

/*
 * Ethernet, IPv4, ICMP e UDP: receber (de baixo para cima) e enviar (de
 * cima para baixo). O ARP e o DHCP estão em arp.c e dhcp.c.
 */

#include "net/net.h"
#include "console/console.h"
#include "lib/printf.h"
#include "lib/string.h"
#include "status.h"

#define UDP_PORTS_MAX 8
#define IP_TTL        64

static struct net_device* device;
static struct net_config config;
static uint32_t now;
static bool announce;
static uint16_t next_ip_id = 1;

static struct
{
    uint16_t port;
    net_udp_handler handler;
} udp_ports[UDP_PORTS_MAX];

static const uint8_t broadcast_mac[ETH_ALEN] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

/* ---- Checksum (RFC 1071) ------------------------------------------------- */

uint32_t net_checksum_add(uint32_t sum, const void* data, size_t len)
{
    const uint8_t* p = data;
    for (; len > 1; p += 2, len -= 2)
    {
        sum += (uint32_t)p[0] << 8 | p[1];   /* palavras de 16 bits, big-endian */
    }
    if (len)
    {
        sum += (uint32_t)p[0] << 8;          /* byte que sobra: completa com 0 */
    }
    return sum;
}

uint16_t net_checksum_finish(uint32_t sum)
{
    while (sum >> 16)
    {
        sum = (sum & 0xFFFF) + (sum >> 16);   /* "dá a volta" com o vai-um */
    }
    return net_htons((uint16_t)~sum);       /* pronto para gravar no pacote */
}

uint16_t net_checksum(const void* data, size_t len)
{
    return net_checksum_finish(net_checksum_add(0, data, len));
}

/* ---- Texto ---------------------------------------------------------------- */

void net_format_ip(uint32_t ip, char out[16])
{
    const uint8_t* b = (const uint8_t*)&ip;
    snprintf(out, 16, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

void net_format_mac(const uint8_t mac[ETH_ALEN], char out[18])
{
    snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

int net_prefix_length(uint32_t netmask)
{
    int bits = 0;
    for (uint32_t m = net_ntohl(netmask); m & 0x80000000u; m <<= 1)
    {
        bits++;
    }
    return bits;
}

/* ---- Estado ---------------------------------------------------------------- */

void net_init(struct net_device* dev)
{
    device = dev;
    memset(&config, 0, sizeof(config));
    memset(udp_ports, 0, sizeof(udp_ports));
    announce = false;
    arp_reset();
    dhcp_reset();
}

struct net_device* net_device(void)
{
    return device;
}

const struct net_config* net_config(void)
{
    return &config;
}

uint32_t net_now(void)
{
    return now;
}

void net_announce_when_configured(bool value)
{
    announce = value;
}

void net_set_config(const struct net_config* c)
{
    config = *c;
    if (announce && config.configured)
    {
        char ip[16], gw[16];
        net_format_ip(config.ip, ip);
        net_format_ip(config.gateway, gw);
        kprintf("[rede] %s/%d, gateway %s (DHCP)\n", ip, net_prefix_length(config.netmask), gw);
        announce = false;
    }
}

void net_tick(uint32_t now_ms)
{
    now = now_ms;
    if (device)
    {
        dhcp_tick(now_ms);
        arp_tick(now_ms);
    }
}

/* ---- Envio ------------------------------------------------------------------- */

static bool is_broadcast(uint32_t dst)
{
    return dst == IP_BROADCAST ||
           (config.configured && config.netmask && dst == (config.ip | ~config.netmask));
}

int net_send_ipv4(uint32_t dst, uint8_t proto, const void* payload, uint16_t len)
{
    if (!device)
    {
        return -ENODEV;
    }
    if (len > ETH_MTU - sizeof(struct ipv4_header))
    {
        return -EINVARG;   /* sem fragmentação: quem envia cabe num quadro */
    }

    static uint8_t frame[ETH_FRAME_MAX];
    struct eth_header* eth = (struct eth_header*)frame;
    struct ipv4_header* ip = (struct ipv4_header*)(frame + ETH_HEADER);
    memcpy(eth->src, device->mac, ETH_ALEN);
    eth->type = net_htons(ETH_TYPE_IPV4);

    ip->ver_ihl = 0x45;
    ip->tos = 0;
    ip->total_len = net_htons((uint16_t)(sizeof(*ip) + len));
    ip->id = net_htons(next_ip_id++);
    ip->flags_frag = net_htons(0x4000);   /* não fragmentar */
    ip->ttl = IP_TTL;
    ip->proto = proto;
    ip->checksum = 0;
    ip->src = config.configured ? config.ip : 0;   /* 0.0.0.0 durante o DHCP */
    ip->dst = dst;
    ip->checksum = net_checksum(ip, sizeof(*ip));
    memcpy(frame + ETH_HEADER + sizeof(*ip), payload, len);
    uint16_t total = (uint16_t)(ETH_HEADER + sizeof(*ip) + len);

    if (is_broadcast(dst))
    {
        memcpy(eth->dst, broadcast_mac, ETH_ALEN);
        return device->send(device, frame, total);
    }
    if (!config.configured)
    {
        return -EIO;   /* sem endereço não há rota, só broadcast */
    }

    /* Na mesma rede, direto; fora dela, pelo gateway. */
    bool local = (dst & config.netmask) == (config.ip & config.netmask);
    uint32_t next_hop = local ? dst : config.gateway;
    if (arp_lookup(next_hop, eth->dst))
    {
        return device->send(device, frame, total);
    }
    return arp_queue(next_hop, frame, total, now);
}

int net_send_udp(uint16_t src_port, uint32_t dst, uint16_t dst_port, const void* data, uint16_t len)
{
    static uint8_t packet[ETH_MTU];
    if (len > sizeof(packet) - sizeof(struct ipv4_header) - sizeof(struct udp_header))
    {
        return -EINVARG;
    }
    struct udp_header* udp = (struct udp_header*)packet;
    uint16_t udp_len = (uint16_t)(sizeof(*udp) + len);
    udp->src_port = net_htons(src_port);
    udp->dst_port = net_htons(dst_port);
    udp->length = net_htons(udp_len);
    udp->checksum = 0;
    memcpy(packet + sizeof(*udp), data, len);

    /* O checksum do UDP cobre um "pseudo-cabeçalho" com os endereços IP. */
    uint32_t src = config.configured ? config.ip : 0;
    uint8_t pseudo[12];
    memcpy(pseudo, &src, 4);
    memcpy(pseudo + 4, &dst, 4);
    pseudo[8] = 0;
    pseudo[9] = IP_PROTO_UDP;
    uint16_t be_len = net_htons(udp_len);
    memcpy(pseudo + 10, &be_len, 2);
    uint16_t sum = net_checksum_finish(net_checksum_add(net_checksum_add(0, pseudo, 12), packet, udp_len));
    udp->checksum = sum ? sum : 0xFFFF;   /* 0 significaria "sem checksum" */
    return net_send_ipv4(dst, IP_PROTO_UDP, packet, udp_len);
}

int net_udp_bind(uint16_t port, net_udp_handler handler)
{
    for (int i = 0; i < UDP_PORTS_MAX; i++)
    {
        if (udp_ports[i].port == port)
        {
            return -EISTKN;
        }
    }
    for (int i = 0; i < UDP_PORTS_MAX; i++)
    {
        if (!udp_ports[i].port)
        {
            udp_ports[i].port = port;
            udp_ports[i].handler = handler;
            return PEACHOS_ALL_OK;
        }
    }
    return -ENOMEM;
}

void net_udp_unbind(uint16_t port)
{
    for (int i = 0; i < UDP_PORTS_MAX; i++)
    {
        if (udp_ports[i].port == port)
        {
            udp_ports[i].port = 0;
            udp_ports[i].handler = NULL;
        }
    }
}

/* ---- Recepção --------------------------------------------------------------- */

static void icmp_receive(const struct ipv4_header* ip, const uint8_t* data, uint16_t len)
{
    if (len < sizeof(struct icmp_header) || net_checksum(data, len) != 0)
    {
        return;
    }
    const struct icmp_header* icmp = (const struct icmp_header*)data;
    if (icmp->type != 8 || icmp->code != 0 || !config.configured || ip->dst != config.ip)
    {
        return;   /* só respondemos ping endereçado a nós */
    }
    static uint8_t reply[ETH_MTU];
    memcpy(reply, data, len);
    struct icmp_header* r = (struct icmp_header*)reply;
    r->type = 0;
    r->checksum = 0;
    r->checksum = net_checksum(reply, len);
    net_send_ipv4(ip->src, IP_PROTO_ICMP, reply, len);
}

static void udp_receive(const struct ipv4_header* ip, const uint8_t* data, uint16_t len)
{
    if (len < sizeof(struct udp_header))
    {
        return;
    }
    const struct udp_header* udp = (const struct udp_header*)data;
    uint16_t udp_len = net_ntohs(udp->length);
    if (udp_len < sizeof(*udp) || udp_len > len)
    {
        return;
    }
    if (udp->checksum)
    {
        uint8_t pseudo[12];
        memcpy(pseudo, &ip->src, 4);
        memcpy(pseudo + 4, &ip->dst, 4);
        pseudo[8] = 0;
        pseudo[9] = IP_PROTO_UDP;
        memcpy(pseudo + 10, &udp->length, 2);
        uint32_t sum = net_checksum_add(net_checksum_add(0, pseudo, 12), data, udp_len);
        if (net_checksum_finish(sum) != 0)
        {
            return;   /* corrompido no caminho */
        }
    }
    uint16_t port = net_ntohs(udp->dst_port);
    for (int i = 0; i < UDP_PORTS_MAX; i++)
    {
        if (udp_ports[i].port == port && udp_ports[i].handler)
        {
            udp_ports[i].handler(ip->src, net_ntohs(udp->src_port), data + sizeof(*udp),
                                 (uint16_t)(udp_len - sizeof(*udp)));
            return;
        }
    }
}

static void ipv4_receive(const uint8_t* data, uint16_t len)
{
    if (len < sizeof(struct ipv4_header))
    {
        return;
    }
    const struct ipv4_header* ip = (const struct ipv4_header*)data;
    uint16_t header_len = (uint16_t)((ip->ver_ihl & 0x0F) * 4);
    uint16_t total = net_ntohs(ip->total_len);
    if ((ip->ver_ihl >> 4) != 4 || header_len < sizeof(*ip) || total < header_len || total > len ||
        net_checksum(ip, header_len) != 0)
    {
        return;
    }
    if (net_ntohs(ip->flags_frag) & 0x3FFF)
    {
        return;   /* fragmentos: não remontamos (quem manda para nós cabe num quadro) */
    }
    bool for_us = ip->dst == IP_BROADCAST || !config.configured || ip->dst == config.ip ||
                  is_broadcast(ip->dst);
    if (!for_us)
    {
        return;
    }
    const uint8_t* payload = data + header_len;
    uint16_t payload_len = (uint16_t)(total - header_len);
    if (ip->proto == IP_PROTO_ICMP)
    {
        icmp_receive(ip, payload, payload_len);
    }
    else if (ip->proto == IP_PROTO_UDP)
    {
        udp_receive(ip, payload, payload_len);
    }
}

void net_receive(const void* frame, uint16_t len)
{
    if (!device || len < ETH_HEADER)
    {
        return;
    }
    const struct eth_header* eth = frame;
    if (memcmp(eth->dst, device->mac, ETH_ALEN) != 0 && memcmp(eth->dst, broadcast_mac, ETH_ALEN) != 0)
    {
        return;   /* não é para nós */
    }
    const uint8_t* payload = (const uint8_t*)frame + ETH_HEADER;
    uint16_t payload_len = (uint16_t)(len - ETH_HEADER);
    uint16_t type = net_ntohs(eth->type);
    if (type == ETH_TYPE_ARP && payload_len >= sizeof(struct arp_packet))
    {
        arp_receive((const struct arp_packet*)payload);
    }
    else if (type == ETH_TYPE_IPV4)
    {
        ipv4_receive(payload, payload_len);
    }
}

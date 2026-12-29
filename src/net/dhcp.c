/*
 * Cliente DHCP (RFC 2131): como a máquina descobre o próprio endereço.
 *
 *   cliente                              servidor (o QEMU: 10.0.2.2)
 *   DISCOVER  0.0.0.0 → 255.255.255.255  "alguém me dá um endereço?"
 *                                OFFER   "pode usar 10.0.2.15"
 *   REQUEST   0.0.0.0 → 255.255.255.255  "quero o 10.0.2.15 do servidor X"
 *                                ACK     "é seu, por 86400 s; gateway, DNS..."
 *
 * Tudo vai por broadcast porque o cliente ainda não tem endereço. O xid
 * (número da transação) liga as respostas ao pedido. Sem resposta, o pedido
 * é repetido com espera dobrando (1, 2, 4, 8, 8... s).
 *
 * Renovar o empréstimo (T1/T2) fica para depois: o QEMU empresta por um dia.
 */

#include "net/net.h"
#include "lib/string.h"

#define DHCP_CLIENT_PORT 68
#define DHCP_SERVER_PORT 67
#define DHCP_MAGIC       0x63825363u

#define BOOTREQUEST 1
#define BOOTREPLY   2

/* tipos de mensagem (opção 53) */
#define DHCPDISCOVER 1
#define DHCPOFFER    2
#define DHCPREQUEST  3
#define DHCPACK      5
#define DHCPNAK      6

/* opções */
#define OPT_PAD          0
#define OPT_SUBNET_MASK  1
#define OPT_ROUTER       3
#define OPT_DNS          6
#define OPT_REQUESTED_IP 50
#define OPT_LEASE_TIME   51
#define OPT_MESSAGE_TYPE 53
#define OPT_SERVER_ID    54
#define OPT_PARAM_LIST   55
#define OPT_END          255

#define RETRY_FIRST_MS 1000
#define RETRY_MAX_MS   8000

struct dhcp_message
{
    uint8_t op, htype, hlen, hops;
    uint32_t xid;
    uint16_t secs, flags;
    uint32_t ciaddr, yiaddr, siaddr, giaddr;
    uint8_t chaddr[16];
    uint8_t sname[64];
    uint8_t file[128];
    uint32_t magic;
    uint8_t options[308];   /* 548 bytes no total: o que todo servidor aceita */
} __attribute__((packed));

_Static_assert(sizeof(struct dhcp_message) == 548, "mensagem DHCP de 548 bytes");

static enum { DHCP_IDLE, DHCP_SELECTING, DHCP_REQUESTING, DHCP_BOUND } state;
static uint32_t xid;
static uint32_t retry_at;
static uint32_t retry_delay;
static uint32_t offered_ip;
static uint32_t server_id;

static void handle_reply(void* context, const struct net_udp_datagram* d);

void dhcp_reset(void)
{
    state = DHCP_IDLE;
    net_udp_unbind(DHCP_CLIENT_PORT);
}

static void send_message(uint8_t type)
{
    static struct dhcp_message m;
    struct net_device* dev = net_device();
    memset(&m, 0, sizeof(m));
    m.op = BOOTREQUEST;
    m.htype = 1;   /* Ethernet */
    m.hlen = ETH_ALEN;
    m.xid = xid;
    m.flags = net_htons(0x8000);   /* responda por broadcast: ainda não temos IP */
    memcpy(m.chaddr, dev->mac, ETH_ALEN);
    m.magic = net_htonl(DHCP_MAGIC);

    uint8_t* o = m.options;
    *o++ = OPT_MESSAGE_TYPE;
    *o++ = 1;
    *o++ = type;
    if (type == DHCPREQUEST)
    {
        *o++ = OPT_REQUESTED_IP;
        *o++ = 4;
        memcpy(o, &offered_ip, 4);
        o += 4;
        *o++ = OPT_SERVER_ID;
        *o++ = 4;
        memcpy(o, &server_id, 4);
        o += 4;
    }
    static const uint8_t wanted[] = { OPT_SUBNET_MASK, OPT_ROUTER, OPT_DNS, OPT_LEASE_TIME, OPT_SERVER_ID };
    *o++ = OPT_PARAM_LIST;
    *o++ = sizeof(wanted);
    memcpy(o, wanted, sizeof(wanted));
    o += sizeof(wanted);
    *o = OPT_END;

    net_send_udp(DHCP_CLIENT_PORT, IP_BROADCAST, DHCP_SERVER_PORT, &m, sizeof(m));
}

static void start(uint32_t now_ms)
{
    const uint8_t* mac = net_device()->mac;
    /* Diferente a cada boot e a cada máquina; repetível nos testes. */
    xid = ((uint32_t)mac[2] << 24 | (uint32_t)mac[3] << 16 | (uint32_t)mac[4] << 8 | mac[5]) ^ now_ms ^
          0x50454143u;   /* "PEAC" */
    state = DHCP_SELECTING;
    retry_delay = RETRY_FIRST_MS;
    retry_at = now_ms + retry_delay;
    net_udp_unbind(DHCP_CLIENT_PORT);
    net_udp_bind(DHCP_CLIENT_PORT, handle_reply, NULL);
    send_message(DHCPDISCOVER);
}

void dhcp_tick(uint32_t now_ms)
{
    if (state == DHCP_IDLE)
    {
        if (net_device()->link_up)
        {
            start(now_ms);
        }
        return;
    }
    if ((state == DHCP_SELECTING || state == DHCP_REQUESTING) && (int32_t)(now_ms - retry_at) >= 0)
    {
        send_message(state == DHCP_SELECTING ? DHCPDISCOVER : DHCPREQUEST);
        retry_delay = retry_delay * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : retry_delay * 2;
        retry_at = now_ms + retry_delay;
    }
}

/* Uma opção de 4 bytes (endereço ou número), se presente. */
struct options
{
    int type;
    bool has_mask, has_router, has_dns, has_server, has_lease;
    uint32_t mask, router, dns, server, lease;
};

static bool parse_options(const uint8_t* p, const uint8_t* end, struct options* out)
{
    memset(out, 0, sizeof(*out));
    out->type = -1;
    while (p < end && *p != OPT_END)
    {
        if (*p == OPT_PAD)
        {
            p++;
            continue;
        }
        if (end - p < 2 || end - p < 2 + p[1])
        {
            return false;   /* opção cortada: mensagem inválida */
        }
        uint8_t code = p[0], len = p[1];
        const uint8_t* value = p + 2;
        if (code == OPT_MESSAGE_TYPE && len == 1)
        {
            out->type = value[0];
        }
        else if (len >= 4)
        {
            uint32_t v;
            memcpy(&v, value, 4);   /* listas (vários roteadores): fica o primeiro */
            switch (code)
            {
            case OPT_SUBNET_MASK: out->mask = v; out->has_mask = true; break;
            case OPT_ROUTER:      out->router = v; out->has_router = true; break;
            case OPT_DNS:         out->dns = v; out->has_dns = true; break;
            case OPT_SERVER_ID:   out->server = v; out->has_server = true; break;
            case OPT_LEASE_TIME:  out->lease = net_ntohl(v); out->has_lease = true; break;
            default: break;
            }
        }
        p += 2 + len;
    }
    return true;
}

static void handle_reply(void* context, const struct net_udp_datagram* d)
{
    const uint8_t* data = d->data;
    uint16_t len = d->len;
    size_t header = offsetof(struct dhcp_message, options);
    if (len < header || d->src_port != DHCP_SERVER_PORT)
    {
        return;
    }
    const struct dhcp_message* m = (const struct dhcp_message*)data;
    if (m->op != BOOTREPLY || m->xid != xid || net_ntohl(m->magic) != DHCP_MAGIC ||
        memcmp(m->chaddr, net_device()->mac, ETH_ALEN) != 0)
    {
        return;   /* não é resposta ao nosso pedido */
    }
    struct options opt;
    if (!parse_options(data + header, data + len, &opt))
    {
        return;
    }

    if (state == DHCP_SELECTING && opt.type == DHCPOFFER && m->yiaddr)
    {
        offered_ip = m->yiaddr;
        server_id = opt.has_server ? opt.server : d->src_ip;
        state = DHCP_REQUESTING;
        retry_delay = RETRY_FIRST_MS;
        retry_at = net_now() + retry_delay;
        send_message(DHCPREQUEST);
    }
    else if (state == DHCP_REQUESTING && opt.type == DHCPACK && m->yiaddr == offered_ip)
    {
        struct net_config c = { 0 };
        c.configured = true;
        c.ip = m->yiaddr;
        c.netmask = opt.has_mask ? opt.mask : ip_addr(255, 255, 255, 0);
        c.gateway = opt.has_router ? opt.router : 0;
        c.dns = opt.has_dns ? opt.dns : 0;
        c.dhcp_server = server_id;
        c.lease_seconds = opt.has_lease ? opt.lease : 0;
        state = DHCP_BOUND;
        net_set_config(&c);
    }
    else if (state == DHCP_REQUESTING && opt.type == DHCPNAK)
    {
        start(net_now());   /* o servidor recusou: começa de novo */
    }
}

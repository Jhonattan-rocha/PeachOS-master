#ifndef PEACHOS_NET_H
#define PEACHOS_NET_H

/**
 * @file net.h
 * @brief A pilha de rede: Ethernet, ARP, IPv4, ICMP, UDP e o cliente DHCP.
 *
 * A pilha não conhece a placa: fala com uma struct net_device (o e1000 é
 * uma). Por isso ela roda inteira nos testes de host, com um dispositivo de
 * mentira que guarda os quadros enviados e injeta quadros montados à mão.
 *
 * Tudo roda com as interrupções desligadas: no tratador da IRQ da placa, no
 * do timer ou numa syscall (que no PeachOS também é interrupt gate). Nunca
 * há duas execuções da pilha ao mesmo tempo, e por isso não há travas.
 *
 * Endereços IPv4 ficam em ORDEM DE REDE (os bytes como aparecem no
 * pacote) num uint32_t: ip_addr(10, 0, 2, 15) monta um.
 *
 * Loopback: o que vai para 127.0.0.0/8 ou para o nosso próprio IP não sai
 * pela placa. O pacote volta para a entrada da pilha (funciona até sem
 * placa, como a interface "lo" do Linux).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ETH_ALEN       6
#define ETH_HEADER     14
#define ETH_MTU        1500                    /* maior pacote IP num quadro  */
#define ETH_FRAME_MAX  (ETH_HEADER + ETH_MTU)  /* sem o CRC, que a placa põe  */

#define ETH_TYPE_IPV4  0x0800
#define ETH_TYPE_ARP   0x0806

#define IP_PROTO_ICMP  1
#define IP_PROTO_UDP   17

#define IP_BROADCAST   0xFFFFFFFFu
#define IP_LOOPBACK    0x0100007Fu             /* 127.0.0.1 em ordem de rede */

/* Maior carga UDP que cabe num quadro (sem fragmentar). */
#define UDP_PAYLOAD_MAX (ETH_MTU - 20 - 8)

/* ---- Ordem de bytes ----------------------------------------------------- */
/* A rede é big-endian; o x86, little-endian. */

static inline uint16_t net_htons(uint16_t x)
{
    return (uint16_t)((x << 8) | (x >> 8));
}

static inline uint32_t net_htonl(uint32_t x)
{
    return __builtin_bswap32(x);
}

#define net_ntohs net_htons
#define net_ntohl net_htonl

static inline uint32_t ip_addr(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    return (uint32_t)a | (uint32_t)b << 8 | (uint32_t)c << 16 | (uint32_t)d << 24;
}

/* ---- Cabeçalhos (campos em ordem de rede) -------------------------------- */

struct eth_header
{
    uint8_t dst[ETH_ALEN];
    uint8_t src[ETH_ALEN];
    uint16_t type;
} __attribute__((packed));

struct arp_packet
{
    uint16_t htype;     /* 1 = Ethernet       */
    uint16_t ptype;     /* 0x0800 = IPv4      */
    uint8_t hlen;       /* 6                  */
    uint8_t plen;       /* 4                  */
    uint16_t oper;      /* 1 pedido, 2 resposta */
    uint8_t sha[ETH_ALEN];
    uint32_t spa;
    uint8_t tha[ETH_ALEN];
    uint32_t tpa;
} __attribute__((packed));

struct ipv4_header
{
    uint8_t ver_ihl;     /* 0x45: versão 4, cabeçalho de 5 palavras (20 bytes) */
    uint8_t tos;
    uint16_t total_len;
    uint16_t id;
    uint16_t flags_frag; /* bit 14 = não fragmentar; bit 13 + 13 bits = fragmento */
    uint8_t ttl;
    uint8_t proto;
    uint16_t checksum;
    uint32_t src;
    uint32_t dst;
} __attribute__((packed));

struct icmp_header
{
    uint8_t type;        /* 8 pedido de eco (ping), 0 resposta */
    uint8_t code;
    uint16_t checksum;
    uint16_t id;
    uint16_t seq;
} __attribute__((packed));

struct udp_header
{
    uint16_t src_port;
    uint16_t dst_port;
    uint16_t length;     /* cabeçalho + dados */
    uint16_t checksum;   /* 0 = não calculado (permitido no IPv4) */
} __attribute__((packed));

_Static_assert(sizeof(struct eth_header) == 14, "Ethernet");
_Static_assert(sizeof(struct arp_packet) == 28, "ARP");
_Static_assert(sizeof(struct ipv4_header) == 20, "IPv4");
_Static_assert(sizeof(struct udp_header) == 8, "UDP");

/* ---- A placa e a configuração ------------------------------------------- */

struct net_device
{
    const char* name;
    uint8_t mac[ETH_ALEN];
    /* O cabo está "ligado" (a placa negociou com o outro lado). O DHCP só
     * começa com o link de pé: antes disso, as respostas se perdem. */
    bool link_up;
    /** Envia um quadro Ethernet completo (sem o CRC). 0 ou erro. */
    int (*send)(struct net_device* dev, const void* frame, uint16_t len);
};

struct net_config
{
    bool configured;     /* o DHCP terminou */
    uint32_t ip;
    uint32_t netmask;
    uint32_t gateway;
    uint32_t dns;
    uint32_t dhcp_server;
    uint32_t lease_seconds;
};

/** Liga a pilha à placa. O DHCP começa no próximo net_tick. */
void net_init(struct net_device* dev);

/** A placa chama para cada quadro recebido. */
void net_receive(const void* frame, uint16_t len);

/** O timer chama: retransmissões do DHCP, ARPs pendentes que expiraram. */
void net_tick(uint32_t now_ms);

const struct net_config* net_config(void);
struct net_device* net_device(void);

/** Quando o DHCP terminar, avisa no console (se o boot desistiu de esperar). */
void net_announce_when_configured(bool announce);

struct net_stats
{
    uint32_t rx_packets;   /* quadros que a placa entregou */
    uint32_t rx_bytes;
    uint32_t tx_packets;   /* quadros entregues à placa    */
    uint32_t tx_bytes;
};

const struct net_stats* net_stats(void);

/* ---- Endereços ------------------------------------------------------------ */

/** 127.0.0.0/8. */
bool net_is_loopback(uint32_t ip);
/** Um endereço desta máquina: loopback ou o IP que o DHCP deu. */
bool net_is_local_address(uint32_t ip);
/** 255.255.255.255 ou o broadcast da nossa rede. */
bool net_is_broadcast(uint32_t ip);
/** O endereço de origem de um pacote para @p dst (0.0.0.0 se ainda sem IP). */
uint32_t net_source_address(uint32_t dst);

/* ---- Envio --------------------------------------------------------------- */

/**
 * Monta o cabeçalho IPv4 e envia (resolvendo o MAC por ARP se preciso).
 * @return 0 (enviado, ou na fila do ARP), -EMSGSIZE, -EINVARG (destino
 *         0.0.0.0 ou multicast), -ENETUNREACH (sem placa ou sem endereço)
 *         ou -EAGAIN (filas cheias)
 */
int net_send_ipv4(uint32_t dst, uint8_t proto, const void* payload, uint16_t len);

int net_send_udp(uint16_t src_port, uint32_t dst, uint16_t dst_port, const void* data, uint16_t len);
/** Como net_send_udp, com o IP de origem; 0 = o de net_source_address. */
int net_send_udp_from(uint32_t src, uint16_t src_port, uint32_t dst, uint16_t dst_port, const void* data,
                      uint16_t len);

/** Entrega um quadro à placa, contando-o em net_stats. */
int net_device_send(const void* frame, uint16_t len);

/** Um datagrama UDP que chegou (portas na ordem do x86, endereços na de rede). */
struct net_udp_datagram
{
    uint32_t src_ip;
    uint32_t dst_ip;
    uint16_t src_port;
    uint16_t dst_port;
    const uint8_t* data;
    uint16_t len;
};

typedef void (*net_udp_handler)(void* context, const struct net_udp_datagram* datagram);

/**
 * Quem recebe os datagramas UDP que chegam na porta @p port.
 * @return 0, -EADDRINUSE (a porta já tem dono) ou -ENOMEM (tabela cheia)
 */
int net_udp_bind(uint16_t port, net_udp_handler handler, void* context);
void net_udp_unbind(uint16_t port);
bool net_udp_port_in_use(uint16_t port);

/* ---- Checksum da internet (RFC 1071) ------------------------------------- */

/** Soma de complemento de um, em pedaços: comece com 0 e termine com finish. */
uint32_t net_checksum_add(uint32_t sum, const void* data, size_t len);
uint16_t net_checksum_finish(uint32_t sum);
uint16_t net_checksum(const void* data, size_t len);

/* ---- Texto ---------------------------------------------------------------- */

void net_format_ip(uint32_t ip, char out[16]);
void net_format_mac(const uint8_t mac[ETH_ALEN], char out[18]);
/** 255.255.255.0 → 24 */
int net_prefix_length(uint32_t netmask);

/* ---- ARP (arp.c) ---------------------------------------------------------- */

void arp_reset(void);
void arp_receive(const struct arp_packet* p);
bool arp_lookup(uint32_t ip, uint8_t mac[ETH_ALEN]);
void arp_request(uint32_t ip);
/** Guarda o quadro (sem o MAC de destino) até o ARP de @p next_hop responder. */
int arp_queue(uint32_t next_hop, const uint8_t* frame, uint16_t len, uint32_t now_ms);
void arp_tick(uint32_t now_ms);

/* ---- DHCP (dhcp.c) -------------------------------------------------------- */

void dhcp_reset(void);
void dhcp_tick(uint32_t now_ms);

/* uso interno da pilha */
void net_set_config(const struct net_config* config);
uint32_t net_now(void);

#endif

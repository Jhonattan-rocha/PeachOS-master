#ifndef PEACHOS_ABI_SOCKET_H
#define PEACHOS_ABI_SOCKET_H

/**
 * @file socket.h
 * @brief Sockets: estruturas e constantes da ABI (etapa 4b).
 *
 * Acrescentado à ABI v1 (decisão R1 de docs/design/rede.md): só se
 * acrescenta, nada aqui muda de valor nem de layout.
 *
 * Os VALORES das constantes e o LAYOUT das structs são os do Linux i386
 * (AF_INET = 2, SOCK_DGRAM = 2, sockaddr_in com 16 bytes...). Não custa nada
 * agora e poupa trabalho duas vezes: código portado que grava esses números
 * funciona, e a camada de compatibilidade com o Linux (etapa 7) repassa as
 * structs sem tradução. Os códigos de ERRO não seguem o Linux: são os de
 * peachos/errno.h, como em todas as syscalls.
 *
 * Endereços e portas dentro das structs ficam em ORDEM DE REDE (big-endian),
 * como no Unix: use htons/htonl (arpa/inet.h na libpeach).
 */

#include <stdint.h>

/* Famílias de endereço */
#define PEACHOS_AF_UNSPEC 0   /**< em connect(): desfaz a associação     */
#define PEACHOS_AF_INET   2   /**< IPv4                                   */

/* Tipos de socket */
#define PEACHOS_SOCK_STREAM 1   /**< TCP (ainda não: etapa 4e)            */
#define PEACHOS_SOCK_DGRAM  2   /**< UDP                                  */

/* Protocolos (o número do campo "protocolo" do IPv4) */
#define PEACHOS_IPPROTO_IP  0   /**< "o padrão do tipo"                   */
#define PEACHOS_IPPROTO_TCP 6
#define PEACHOS_IPPROTO_UDP 17

/** 0.0.0.0 em bind(): qualquer endereço desta máquina. (Os outros INADDR_*
 *  ficam na libpeach, em ordem do host como no Unix: htonl(INADDR_LOOPBACK).) */
#define PEACHOS_INADDR_ANY 0u

/* Flags de sendto/recvfrom */
#define PEACHOS_MSG_PEEK     0x02   /**< recvfrom: olha sem tirar da fila      */
#define PEACHOS_MSG_DONTWAIT 0x40   /**< não bloqueia: -EAGAIN se não houver   */

/* setsockopt(fd, PEACHOS_SOL_SOCKET, opção, &valor, tamanho) */
#define PEACHOS_SOL_SOCKET   1
#define PEACHOS_SO_BROADCAST 6    /**< int: permite enviar para broadcast    */
#define PEACHOS_SO_RCVTIMEO  20   /**< struct peachos_timeval: prazo do
                                       recvfrom; 0 = espera para sempre     */

/** Maior datagrama UDP: um quadro Ethernet (1500) menos IPv4 (20) e UDP (8).
 *  O PeachOS não fragmenta pacotes IP. */
#define PEACHOS_UDP_PAYLOAD_MAX 1472

/** Endereço IPv4 + porta. 16 bytes, como o sockaddr_in do Linux. */
struct peachos_sockaddr_in
{
    uint16_t family;    /**< PEACHOS_AF_INET                      */
    uint16_t port;      /**< ordem de rede                        */
    uint32_t addr;      /**< ordem de rede                        */
    uint8_t zero[8];    /**< não usado; complete com zeros        */
};

/** Duração (SO_RCVTIMEO). 8 bytes, como o timeval do Linux i386. */
struct peachos_timeval
{
    int32_t sec;
    int32_t usec;       /**< 0 a 999999                           */
};

/** Preenchida por SYS_NETINFO: uma placa de rede e a configuração dela. */
struct peachos_netinfo
{
    char name[16];          /**< nome da interface: "eth0"                */
    char driver[16];        /**< "e1000"                                  */
    uint8_t mac[6];
    uint8_t link_up;        /**< 1 = cabo ligado                          */
    uint8_t configured;     /**< 1 = tem endereço (o DHCP terminou)       */
    uint32_t ip;            /**< ordem de rede, como os três seguintes    */
    uint32_t netmask;
    uint32_t gateway;
    uint32_t dns;
    uint32_t dhcp_server;   /**< quem deu o endereço                      */
    uint32_t lease_seconds; /**< validade do empréstimo do DHCP           */
    uint32_t rx_packets;    /**< quadros recebidos pela placa             */
    uint32_t rx_bytes;
    uint32_t tx_packets;    /**< quadros enviados                         */
    uint32_t tx_bytes;
};

_Static_assert(sizeof(struct peachos_sockaddr_in) == 16, "sockaddr_in do Linux tem 16 bytes");
_Static_assert(sizeof(struct peachos_timeval) == 8, "timeval do Linux i386 tem 8 bytes");
_Static_assert(sizeof(struct peachos_netinfo) == 80, "layout da ABI");

#endif

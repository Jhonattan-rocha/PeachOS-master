/*
 * udp — envia e recebe datagramas UDP. Serve para experimentar a rede e
 * para os testes de integração, que conversam com um servidor no host.
 *
 *   udp send [-w ms] HOST PORTA TEXTO...   envia e mostra a resposta
 *   udp listen PORTA [N]                   mostra o que chega (N datagramas)
 *   udp echo PORTA [N]                     devolve cada datagrama a quem mandou
 *
 * No QEMU (rede "user"), 10.0.2.2 é o próprio computador: um servidor
 * escutando em 127.0.0.1 lá recebe o que o PeachOS manda para 10.0.2.2.
 *
 * Saída: 0 se deu certo; 1 se `send` não teve resposta; 2 se houve erro.
 */

#include "peachos.h"
#include "stdio/stdio.h"
#include "stdlib/stdlib.h"
#include "string/string.h"
#include "sys/socket.h"
#include "arpa/inet.h"

#define DEFAULT_WAIT_MS 2000

static int usage(void)
{
    printf("uso: udp send [-w ms] HOST PORTA TEXTO...\n"
           "     udp listen PORTA [N]\n"
           "     udp echo PORTA [N]\n");
    return 2;
}

static int fail(const char* what, int error)
{
    printf("udp: %s: %s\n", what, peachos_strerror(error));
    return 2;
}

static bool parse_port(const char* text, uint16_t* out)
{
    char* end;
    long value = strtol(text, &end, 10);
    if (*end != '\0' || value < 1 || value > 65535)
    {
        printf("udp: porta invalida: %s\n", text);
        return false;
    }
    *out = (uint16_t)value;
    return true;
}

/* Mostra o datagrama: bytes que não são texto viram '.'. */
static void show(const struct sockaddr_in* from, const char* data, int len)
{
    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &from->sin_addr, ip, sizeof(ip));
    printf("de %s:%u (%d bytes): ", ip, ntohs(from->sin_port), len);
    for (int i = 0; i < len; i++)
    {
        char c = data[i];
        putchar(c >= 32 && c < 127 ? c : '.');
    }
    putchar('\n');
}

static int cmd_send(int argc, char** argv)
{
    unsigned wait_ms = DEFAULT_WAIT_MS;
    int i = 0;
    if (argc > 1 && strcmp(argv[0], "-w") == 0)
    {
        wait_ms = (unsigned)atoi(argv[1]);
        i = 2;
    }
    if (argc - i < 3)
    {
        return usage();
    }

    struct sockaddr_in to;
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    uint16_t port;
    if (inet_pton(AF_INET, argv[i], &to.sin_addr) != 1)
    {
        printf("udp: endereco invalido: %s\n", argv[i]);
        return 2;
    }
    if (!parse_port(argv[i + 1], &port))
    {
        return 2;
    }
    to.sin_port = htons(port);

    /* Os argumentos restantes, separados por espaço, são a mensagem. */
    char message[PEACHOS_UDP_PAYLOAD_MAX];
    size_t len = 0;
    for (int k = i + 2; k < argc; k++)
    {
        size_t n = strlen(argv[k]);
        if (len + n + 1 > sizeof(message))
        {
            return fail("mensagem", -EMSGSIZE);
        }
        if (k > i + 2)
        {
            message[len++] = ' ';
        }
        memcpy(message + len, argv[k], n);
        len += n;
    }

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
    {
        return fail("socket", fd);
    }
    int res = sendto(fd, message, len, 0, (struct sockaddr*)&to, sizeof(to));
    if (res < 0)
    {
        close(fd);
        return fail("sendto", res);
    }
    if (wait_ms == 0)
    {
        close(fd);
        return 0;
    }

    struct timeval tv = { .tv_sec = (int32_t)(wait_ms / 1000), .tv_usec = (int32_t)(wait_ms % 1000 * 1000) };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    char reply[PEACHOS_UDP_PAYLOAD_MAX];
    struct sockaddr_in from;
    socklen_t from_len = sizeof(from);
    int n = recvfrom(fd, reply, sizeof(reply), 0, (struct sockaddr*)&from, &from_len);
    close(fd);
    if (n == -EAGAIN)
    {
        printf("udp: sem resposta em %u ms\n", wait_ms);
        return 1;
    }
    if (n < 0)
    {
        return fail("recvfrom", n);
    }
    show(&from, reply, n);
    return 0;
}

static int cmd_listen(int argc, char** argv, bool echo)
{
    uint16_t port;
    if (argc < 1 || !parse_port(argv[0], &port))
    {
        return argc < 1 ? usage() : 2;
    }
    int count = argc > 1 ? atoi(argv[1]) : 0;   /* 0 = para sempre */

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
    {
        return fail("socket", fd);
    }
    struct sockaddr_in local;
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    int res = bind(fd, (struct sockaddr*)&local, sizeof(local));
    if (res < 0)
    {
        close(fd);
        return fail("bind", res);
    }
    printf("udp: escutando na porta %u\n", port);

    for (int got = 0; count == 0 || got < count; got++)
    {
        char data[PEACHOS_UDP_PAYLOAD_MAX];
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        int n = recvfrom(fd, data, sizeof(data), 0, (struct sockaddr*)&from, &from_len);
        if (n < 0)
        {
            close(fd);
            return fail("recvfrom", n);
        }
        show(&from, data, n);
        if (echo)
        {
            res = sendto(fd, data, (size_t)n, 0, (struct sockaddr*)&from, from_len);
            if (res < 0)
            {
                printf("udp: sendto: %s\n", peachos_strerror(res));
            }
        }
    }
    close(fd);
    return 0;
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        return usage();
    }
    if (strcmp(argv[1], "send") == 0)
    {
        return cmd_send(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "listen") == 0)
    {
        return cmd_listen(argc - 2, argv + 2, false);
    }
    if (strcmp(argv[1], "echo") == 0)
    {
        return cmd_listen(argc - 2, argv + 2, true);
    }
    return usage();
}

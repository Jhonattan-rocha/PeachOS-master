/*
 * send e recv: no Unix também são só sendto/recvfrom sem endereço (é assim
 * na musl). As outras funções de sys/socket.h são syscalls diretas
 * (peachos.asm).
 */

#include "sys/socket.h"

int send(int fd, const void* buf, size_t size, int flags)
{
    return sendto(fd, buf, size, flags, NULL, 0);
}

int recv(int fd, void* buf, size_t size, int flags)
{
    return recvfrom(fd, buf, size, flags, NULL, NULL);
}

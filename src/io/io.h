#ifndef PEACHOS_IO_H
#define PEACHOS_IO_H

/**
 * @file io.h
 * @brief Acesso às portas de E/S do x86 (instruções in/out).
 *
 * São funções inline: cada chamada vira uma única instrução, em vez de uma
 * chamada a uma rotina em assembly como no código original.
 */

#include <stdint.h>
#include <stddef.h>

static inline uint8_t insb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline uint16_t insw(uint16_t port)
{
    uint16_t value;
    __asm__ volatile("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outb(uint16_t port, uint8_t value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline void outw(uint16_t port, uint16_t value)
{
    __asm__ volatile("outw %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint32_t insl(uint16_t port)
{
    uint32_t value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outl(uint16_t port, uint32_t value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

/** Lê @p count words (16 bits) da porta para @p buf (`rep insw`). */
static inline void insw_rep(uint16_t port, void* buf, size_t count)
{
    __asm__ volatile("rep insw" : "+D"(buf), "+c"(count) : "d"(port) : "memory");
}

/** Escreve @p count words (16 bits) de @p buf na porta (`rep outsw`). */
static inline void outsw_rep(uint16_t port, const void* buf, size_t count)
{
    __asm__ volatile("rep outsw" : "+S"(buf), "+c"(count) : "d"(port) : "memory");
}

#endif

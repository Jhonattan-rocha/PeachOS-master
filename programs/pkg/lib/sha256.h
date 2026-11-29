#ifndef PKG_SHA256_H
#define PKG_SHA256_H

/**
 * @file sha256.h
 * @brief SHA-256 (FIPS 180-4) — integridade dos arquivos dos pacotes (D7).
 *
 *   struct pkg_sha256 ctx;
 *   pkg_sha256_init(&ctx);
 *   pkg_sha256_update(&ctx, dados, n);    // quantas vezes precisar
 *   pkg_sha256_final(&ctx, digest);
 */

#include "pkg.h"

#define PKG_SHA256_HEX 65   /* 64 dígitos + '\0' */

struct pkg_sha256
{
    uint32_t state[8];
    uint64_t length;        /* bytes processados */
    uint8_t buffer[64];
    size_t buffered;
};

void pkg_sha256_init(struct pkg_sha256* ctx);
void pkg_sha256_update(struct pkg_sha256* ctx, const void* data, size_t len);
void pkg_sha256_final(struct pkg_sha256* ctx, uint8_t digest[32]);

/** 32 bytes → 64 dígitos hexadecimais minúsculos. */
void pkg_sha256_hex(const uint8_t digest[32], char out[PKG_SHA256_HEX]);

/** SHA-256 de um arquivo inteiro, em hexadecimal; @p size recebe o tamanho. */
int pkg_sha256_file(const char* path, char out[PKG_SHA256_HEX], uint32_t* size);

#endif

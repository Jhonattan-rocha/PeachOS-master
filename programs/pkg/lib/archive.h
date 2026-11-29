#ifndef PKG_ARCHIVE_H
#define PKG_ARCHIVE_H

/**
 * @file archive.h
 * @brief Leitor de tar (formato ustar), em fluxo (decisão D1).
 *
 * Um tar é uma sequência de [cabeçalho de 512 bytes][dados completados até
 * múltiplo de 512], terminada por blocos zerados. Este leitor:
 *   - confere o checksum de cada cabeçalho;
 *   - aceita só arquivos comuns e diretórios (links, dispositivos e
 *     cabeçalhos estendidos PAX/GNU são recusados);
 *   - recusa caminhos perigosos (pkg_path_safe).
 */

#include "pkg.h"

#define PKG_TAR_MAX_ENTRY (64u * 1024 * 1024)

struct pkg_tar_entry
{
    char path[PKG_PATH_MAX];
    bool is_dir;
    uint32_t size;
    uint32_t mode;
};

struct pkg_tar
{
    FILE* f;
    uint32_t remaining;   /* bytes de dados ainda não lidos do membro atual */
    uint32_t padding;     /* bytes até a próxima fronteira de 512           */
    bool done;
};

void pkg_tar_init(struct pkg_tar* tar, FILE* f);

/** Avança para o próximo membro. 1 = membro em @p out, 0 = fim, <0 = erro. */
int pkg_tar_next(struct pkg_tar* tar, struct pkg_tar_entry* out);

/** Lê dados do membro atual. Devolve bytes lidos (0 = fim do membro) ou erro. */
int pkg_tar_read(struct pkg_tar* tar, void* buf, size_t size);

#endif

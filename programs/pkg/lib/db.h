#ifndef PKG_DB_H
#define PKG_DB_H

/**
 * @file db.h
 * @brief Banco de pacotes instalados (decisão D6).
 *
 *   <raiz>/VAR/LIB/PKG/
 *     FORMAT              versão do formato do banco ("1")
 *     LOCAL/<nome>/
 *       PKGINFO           o .PKGINFO do pacote, como veio
 *       FILES             o .FILES (com SHA-256), para remover e verificar
 *
 * Mudanças passam por um nome temporário e um rename, que é o ponto de
 * confirmação. Ao abrir, sobras de operações interrompidas são resolvidas:
 *   .novo-<nome>     adição que não chegou ao rename  → descartada
 *   .removido-<nome> remoção que já passou do rename  → concluída
 */

#include "manifest.h"
#include "package.h"

struct pkg_db
{
    char root[PKG_PATH_MAX];      /* "0:/" no PeachOS, um diretório no Linux */
    char local[PKG_PATH_MAX];     /* <raiz>/VAR/LIB/PKG/LOCAL                */
    int format;
};

/** Abre o banco; com @p create, cria a estrutura se não existir. */
int pkg_db_open(struct pkg_db* db, const char* root, bool create);

/** Chama @p fn para cada pacote instalado (para se fn devolver != 0). */
int pkg_db_list(struct pkg_db* db, int (*fn)(const char* name, void* ctx), void* ctx);

/** PKG_OK se instalado, PKG_ENOENT se não. */
int pkg_db_get(struct pkg_db* db, const char* name, struct pkg_manifest* out);
int pkg_db_files(struct pkg_db* db, const char* name, struct pkg_filelist* out);

/** Qual pacote instalado lista @p path? PKG_ENOENT se nenhum. */
int pkg_db_owner(struct pkg_db* db, const char* path, char owner[PKG_NAME_MAX + 1]);

/** Registra um pacote (o manifesto vai como texto, exatamente como veio). */
int pkg_db_add(struct pkg_db* db, const char* manifest_text, size_t manifest_len,
               const struct pkg_filelist* files);

/** Tira o pacote do banco (não apaga os arquivos dele; isso é da transação). */
int pkg_db_remove(struct pkg_db* db, const char* name);

/**
 * Tira o pacote do banco MOVENDO o registro (PKGINFO + FILES) para @p dest,
 * num único rename. É o ponto de confirmação da remoção (transaction.c):
 * o registro movido vira o diário que diz o que falta apagar.
 */
int pkg_db_detach(struct pkg_db* db, const char* name, const char* dest);

#endif

#ifndef PKG_SYNC_H
#define PKG_SYNC_H

/**
 * @file sync.h
 * @brief As operações com repositórios: `pkg update` e `pkg install NOME`.
 *
 *   update   para cada repositório: baixa o INDEX para SYNC/.novo-<repo>,
 *            valida o arquivo inteiro e só então troca o SYNC/<repo> velho.
 *            Um índice quebrado nunca substitui um bom.
 *
 *   install  1. monta o plano (resolve.h) e confere tudo o que dá para
 *               conferir sem baixar nada;
 *            2. para cada pacote: usa o do cache (VAR/CACHE/PKG) se o
 *               SHA-256 bate com o índice; senão baixa, confere e guarda;
 *            3. instala (transaction.h), um de cada vez, na ordem do plano.
 *
 * Cada pacote é uma transação: se o terceiro de três falhar, os dois
 * primeiros ficam instalados (as dependências deles estão satisfeitas).
 */

#include "repo.h"
#include "transaction.h"

/** Atualiza os índices de todos os repositórios configurados. */
int pkg_update(struct pkg_db* db, const struct pkg_options* opts);

/** Instala @p name e o que faltar das dependências dele, dos repositórios. */
int pkg_sync_install(struct pkg_db* db, const char* name, const struct pkg_options* opts);

#endif

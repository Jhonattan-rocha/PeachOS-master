#ifndef PKG_RESOLVE_H
#define PKG_RESOLVE_H

/**
 * @file resolve.h
 * @brief O plano de uma instalação: o que instalar, em que ordem.
 *
 * `pkg install frase` com frase → frase-dados vira o plano
 * [frase-dados, frase]: as dependências vêm antes de quem depende delas.
 * Uma dependência já satisfeita por um instalado não entra; uma que nenhum
 * repositório satisfaz, ou um ciclo, recusa o plano inteiro.
 *
 * Só lê memória (índices e instalados): não toca no disco, e por isso o
 * plano inteiro é conferido antes de baixar o primeiro pacote.
 */

#include "installed.h"
#include "repo.h"
#include "transaction.h"

struct pkg_plan
{
    const struct pkg_sync_entry** items;   /* na ordem de instalação */
    int count;
    int capacity;
};

/**
 * Acrescenta ao plano o pacote @p name (ou quem o fornece) e as
 * dependências dele que faltam. PKG_EEXIST se já está instalado.
 */
int pkg_plan_add(struct pkg_plan* plan, const struct pkg_sync* sync,
                 const struct pkg_installed* installed, const char* name);

/**
 * Confere o plano inteiro: arquitetura e ABI de cada pacote, e conflitos
 * declarados entre eles e com os instalados (nos dois sentidos).
 * Conflitos de ARQUIVO só aparecem ao instalar cada um (pkg_install).
 */
int pkg_plan_check(const struct pkg_plan* plan, const struct pkg_installed* installed,
                   const struct pkg_options* opts);

void pkg_plan_free(struct pkg_plan* plan);

#endif

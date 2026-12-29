#ifndef PKG_RESOLVE_H
#define PKG_RESOLVE_H

/**
 * @file resolve.h
 * @brief O plano de uma instalação: o que instalar, em que ordem.
 *
 * `pkg install frase` com frase → frase-dados vira o plano
 * [frase-dados, frase]: as dependências vêm antes de quem depende delas.
 * Uma dependência já satisfeita por um instalado não entra; uma que nenhum
 * repositório satisfaz, ou um ciclo, recusa o plano inteiro. Uma que só uma
 * versão mais nova de um instalado satisfaz vira uma ATUALIZAÇÃO no plano.
 *
 * Só lê memória (índices e instalados): não toca no disco, e por isso o
 * plano inteiro é conferido antes de baixar o primeiro pacote.
 */

#include "installed.h"
#include "repo.h"
#include "transaction.h"

struct pkg_plan_item
{
    const struct pkg_sync_entry* e;
    bool upgrade;                 /* troca a versão instalada (senão, instala) */
};

struct pkg_plan
{
    struct pkg_plan_item* items;  /* na ordem de execução */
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
 * Acrescenta a atualização do instalado @p name para a versão do primeiro
 * repositório que o tem (e o que a versão nova precisar). PKG_EEXIST se
 * nenhum repositório tem uma versão mais nova.
 */
int pkg_plan_upgrade(struct pkg_plan* plan, const struct pkg_sync* sync,
                     const struct pkg_installed* installed, const char* name);

/**
 * Confere o ESTADO FINAL: os instalados, com o plano aplicado. Arquitetura
 * e ABI de cada pacote do plano; dependências dele satisfeitas no estado
 * final; conflitos declarados (entre o plano e os instalados, nos dois
 * sentidos, e dentro do plano); e nenhum instalado que estava satisfeito
 * deixa de estar. Conflitos de ARQUIVO só aparecem em cada transação.
 */
int pkg_plan_check(const struct pkg_plan* plan, const struct pkg_installed* installed,
                   const struct pkg_options* opts);

void pkg_plan_free(struct pkg_plan* plan);

#endif

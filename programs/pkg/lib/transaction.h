#ifndef PKG_TRANSACTION_H
#define PKG_TRANSACTION_H

/**
 * @file transaction.h
 * @brief Instalar, remover e conferir pacotes (decisão D8).
 *
 * Toda mudança tem UM ponto de confirmação, que é um rename:
 *
 *   antes dele   nada fora do diário mudou. Se cair a energia, a próxima
 *                execução apaga o que sobrou e é como se nada tivesse
 *                acontecido.
 *   depois dele  a operação vai até o fim. Se cair a energia, a próxima
 *                execução (pkg_recover) termina o que faltou.
 *
 * O diário fica em <raiz>/VAR/LIB/PKG/STAGE:
 *
 *   .novo-<nome>/      instalação sendo preparada: PKGINFO, FILES e cada
 *                      arquivo já conferido pelo SHA-256, com o número dele
 *                      no .FILES como nome ("0", "1"...). Descartado.
 *   instalar-<nome>/   o mesmo, depois do rename de confirmação: os
 *                      arquivos ainda aqui são movidos para o lugar; os que
 *                      já saíram foram movidos antes da queda.
 *   remover-<nome>/    o registro que saiu de LOCAL/ (pkg_db_detach): diz
 *                      quais arquivos ainda precisam ser apagados.
 *   atualizar-<nome>/  como instalar-, mais ANTIGO-PKGINFO e ANTIGO-FILES
 *                      (o registro da versão que sai): o que apagar e quais
 *                      configurações o usuário mudou.
 *
 * Toda operação chama pkg_recover antes de começar, então nunca existe
 * mais de uma pendente.
 */

#include "db.h"

struct pkg_options
{
    /* install: sobrescreve arquivos que existem mas não são de pacote nenhum;
     * remove: remove mesmo pacote essencial ou do qual outros dependem. */
    bool force;
    const char* arch;   /* arquitetura do sistema ("i686"); NULL não confere  */
    int abi;            /* PEACHOS_ABI_VERSION do sistema; 0 não confere      */

    /* Avisos para o usuário ("BIN/x.conf modificado: guardado como..."). */
    void (*notice)(const char* message, void* ctx);
    void* ctx;

    /* Só para testes: simula uma queda de energia depois de N passos
     * (cada arquivo preparado, o rename de confirmação, cada arquivo movido
     * ou apagado, o registro no banco). 0 = nunca. */
    int interrupt_after;
};

/**
 * Instala o pacote do arquivo @p package_path. Confere, nesta ordem:
 * arquitetura e ABI, se já está instalado, dependências, conflitos
 * declarados (nos dois sentidos) e conflitos de arquivo; só então extrai.
 */
int pkg_install(struct pkg_db* db, const char* package_path, const struct pkg_options* opts);

/**
 * Remove o pacote @p name. Recusa pacote essencial (PKG_EPERM) e pacote do
 * qual outro depende (PKG_EDEPEND), a não ser com force. Arquivos de
 * configuração (`backup`) modificados são guardados como CAMINHO.pkgsave.
 * Diretórios só saem se ficarem vazios e nenhum outro pacote os listar.
 */
int pkg_remove(struct pkg_db* db, const char* name, const struct pkg_options* opts);

/**
 * Troca a versão instalada pela do arquivo @p package_path, numa transação
 * só. Recusa versão igual (PKG_EEXIST) ou mais antiga (PKG_EINVAL), a não
 * ser com force, e recusa se algum instalado que dependia da versão antiga
 * deixar de ser satisfeito (PKG_EDEPEND). Configuração (`backup`) mudada
 * pelo usuário é mantida; se o pacote também a mudou, a nova vai para
 * ARQUIVO.pkgnew. Arquivos que a versão nova não tem mais são apagados.
 */
int pkg_upgrade(struct pkg_db* db, const char* package_path, const struct pkg_options* opts);

/** Termina ou descarta operações interrompidas. Devolve quantas tratou. */
int pkg_recover(struct pkg_db* db, const struct pkg_options* opts);

enum pkg_check_problem
{
    PKG_CHECK_MISSING,    /* listado, mas não existe                      */
    PKG_CHECK_TYPE,       /* era diretório e virou arquivo, ou o contrário */
    PKG_CHECK_MODIFIED,   /* SHA-256 ou tamanho diferente                  */
    PKG_CHECK_CONFIG,     /* idem, mas é configuração (`backup`): normal   */
};

typedef void (*pkg_check_fn)(const char* package, const char* path,
                             enum pkg_check_problem problem, void* ctx);

/**
 * Confere os arquivos instalados de @p name contra o FILES do banco.
 * Devolve quantos problemas achou (PKG_CHECK_CONFIG não conta) ou um erro.
 */
int pkg_check(struct pkg_db* db, const char* name, pkg_check_fn fn, void* ctx);

#endif

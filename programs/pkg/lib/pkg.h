#ifndef PKG_H
#define PKG_H

/**
 * @file pkg.h
 * @brief libpkg — biblioteca do gerenciador de pacotes do PeachOS.
 *
 * Desenho e decisões: docs/design/gerenciador-de-pacotes.md.
 * Formatos: docs/conceitos/08-pacotes.md.
 *
 * Toda função que pode falhar devolve PKG_OK (0) ou um PKG_E* negativo, e
 * deixa uma descrição do problema em pkg_error_detail().
 */

#include "platform.h"

#define PKG_FORMAT_VERSION    1     /* campo `format` do .PKGINFO que sabemos ler */
#define PKG_DB_FORMAT_VERSION 1     /* conteúdo de VAR/LIB/PKG/FORMAT             */

#define PKG_NAME_MAX     64
#define PKG_VERSION_MAX  64
#define PKG_PATH_MAX     256
#define PKG_META_MAX     (256 * 1024)   /* limite de .PKGINFO e .FILES */

enum pkg_error
{
    PKG_OK = 0,
    PKG_ENOMEM = -1,        /* memória insuficiente                       */
    PKG_EIO = -2,           /* erro de leitura/escrita                    */
    PKG_ENOENT = -3,        /* não encontrado                             */
    PKG_EFORMAT = -4,       /* arquivo malformado                         */
    PKG_EUNSUPPORTED = -5,  /* formato mais novo que o nosso, origem nova */
    PKG_EINVAL = -6,        /* argumento ou valor inválido                */
    PKG_ECHECKSUM = -7,     /* SHA-256 não confere                        */
    PKG_EEXIST = -8,        /* já existe                                  */
    PKG_ECONFLICT = -9,     /* conflito com outro pacote ou arquivo       */
    PKG_EPATH = -10,        /* caminho perigoso dentro do pacote          */
    PKG_EDEPEND = -11,      /* dependência faltando ou pacote necessário  */
    PKG_EPERM = -12,        /* operação recusada (ex.: pacote essencial)  */
    PKG_EINCOMPATIBLE = -13,/* outra arquitetura ou ABI mais nova         */
};

/** Texto curto para um código PKG_E*. */
const char* pkg_strerror(int error);

/** Detalhe do último erro ("linha 3: chave 'name' repetida"). */
const char* pkg_error_detail(void);

/** Registra o detalhe (estilo printf) e devolve @p error, para usar em `return`. */
int pkg_fail(int error, const char* fmt, ...) __attribute__((format(printf, 2, 3)));

/** Como pkg_fail, mas mantém o detalhe anterior no fim: "contexto: detalhe". */
int pkg_fail_wrap(int error, const char* fmt, ...) __attribute__((format(printf, 2, 3)));

/** Junta raiz + caminho relativo ("0:/" + "BIN/x" → "0:/BIN/x"). */
int pkg_path_join(char* out, size_t size, const char* root, const char* relative);

/**
 * Caminho dentro de um pacote é seguro? Relativo à raiz, sem "..", sem
 * componentes vazios ou ".", sem '\' nem ':', e curto o bastante para caber
 * em PKG_PATH_MAX depois de juntado à raiz. Impede que um pacote escreva
 * fora de onde deve ("../../BIN/shell.elf").
 */
bool pkg_path_safe(const char* relative);

#endif

#ifndef PKG_PLATFORM_H
#define PKG_PLATFORM_H

/**
 * @file platform.h
 * @brief O que muda entre compilar a libpkg para o PeachOS e para o Linux.
 *
 * A libpkg usa só C padrão (stdio, stdlib, string, ctype) mais as funções de
 * diretório de os.h. No PeachOS esses nomes vêm da libpeach; no Linux
 * (PEACHOS_HOST definido), da libc. Assim o mesmo código roda nos testes de
 * host, no build da imagem e dentro do sistema (decisão D9).
 */

#ifdef PEACHOS_HOST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#else
#include "stdio/stdio.h"
#include "stdlib/stdlib.h"
#include "string/string.h"
#include "ctype.h"
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#endif

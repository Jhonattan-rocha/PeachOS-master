#ifndef PEACHOS_USER_CTYPE_H
#define PEACHOS_USER_CTYPE_H

/** @file ctype.h  Nomes padrão do C para lib/ctype.h (ASCII). */

#include "lib/ctype.h"

static inline int isdigit(int c) { return pl_isdigit(c); }
static inline int isalpha(int c) { return pl_isalpha(c); }
static inline int isalnum(int c) { return pl_isalnum(c); }
static inline int isspace(int c) { return pl_isspace(c); }
static inline int isupper(int c) { return pl_isupper(c); }
static inline int islower(int c) { return pl_islower(c); }
static inline int isprint(int c) { return pl_isprint(c); }
static inline int isxdigit(int c) { return pl_isxdigit(c); }
static inline int toupper(int c) { return pl_toupper(c); }
static inline int tolower(int c) { return pl_tolower(c); }

#endif

#ifndef PEACHOS_LIB_CTYPE_H
#define PEACHOS_LIB_CTYPE_H

/**
 * @file ctype.h
 * @brief Classificação de caracteres ASCII (inline, sem tabela de locale).
 */

static inline int pl_isdigit(int c) { return c >= '0' && c <= '9'; }
static inline int pl_isupper(int c) { return c >= 'A' && c <= 'Z'; }
static inline int pl_islower(int c) { return c >= 'a' && c <= 'z'; }
static inline int pl_isalpha(int c) { return pl_isupper(c) || pl_islower(c); }
static inline int pl_isalnum(int c) { return pl_isalpha(c) || pl_isdigit(c); }
static inline int pl_isspace(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}
static inline int pl_isprint(int c) { return c >= 0x20 && c < 0x7F; }
static inline int pl_isxdigit(int c)
{
    return pl_isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
static inline int pl_toupper(int c) { return pl_islower(c) ? c - 'a' + 'A' : c; }
static inline int pl_tolower(int c) { return pl_isupper(c) ? c - 'A' + 'a' : c; }

#endif

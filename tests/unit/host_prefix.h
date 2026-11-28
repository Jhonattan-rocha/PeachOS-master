/*
 * Incluído antes de tudo (-include) nos testes de host.
 *
 * lib/string.c e lib/printf.c definem funções com os mesmos nomes da libc
 * do Linux. Para testar AS NOSSAS implementações sem conflito, elas são
 * renomeadas com o prefixo pl_ — no código testado e nos testes.
 */
#define memset    pl_memset
#define memcpy    pl_memcpy
#define memmove   pl_memmove
#define memcmp    pl_memcmp
#define strlen    pl_strlen
#define strnlen   pl_strnlen
#define strcmp    pl_strcmp
#define strncmp   pl_strncmp
#define strcpy    pl_strcpy
#define strncpy   pl_strncpy
#define strcat    pl_strcat
#define strchr    pl_strchr
#define strrchr   pl_strrchr
#define strncat   pl_strncat
#define strstr    pl_strstr
#define strpbrk   pl_strpbrk
#define strspn    pl_strspn
#define strcspn   pl_strcspn
#define memchr    pl_memchr
#define strtol    pl_strtol
#define strtoul   pl_strtoul
#define strlcpy   pl_strlcpy
#define strlcat   pl_strlcat
#define vsnprintf pl_vsnprintf
#define snprintf  pl_snprintf

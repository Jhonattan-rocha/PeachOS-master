#include "string/string.h"
#include "stdlib/stdlib.h"

char* strdup(const char* str)
{
    return strndup(str, (size_t)-1);
}

char* strndup(const char* str, size_t max)
{
    size_t len = strnlen(str, max);
    char* copy = malloc(len + 1);
    if (copy)
    {
        memcpy(copy, str, len);
        copy[len] = '\0';
    }
    return copy;
}

/*
 * O original só usava a string nova se a análise anterior tivesse ido até o
 * fim (`if (str && !sp)`), e a variável ficava no .bss não zerado (U03/P06).
 * Aqui `str != NULL` sempre reinicia, como manda o padrão C.
 */
static char* next_token = NULL;

char* strtok(char* str, const char* delimiters)
{
    if (str)
    {
        next_token = str;
    }
    if (!next_token)
    {
        return NULL;
    }

    char* start = next_token;
    while (*start && strchr(delimiters, *start))
    {
        start++;
    }
    if (!*start)
    {
        next_token = NULL;
        return NULL;
    }

    char* end = start;
    while (*end && !strchr(delimiters, *end))
    {
        end++;
    }
    if (*end)
    {
        *end = '\0';
        next_token = end + 1;
    }
    else
    {
        next_token = NULL;
    }
    return start;
}

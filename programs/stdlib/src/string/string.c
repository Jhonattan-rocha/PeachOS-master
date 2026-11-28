#include "string/string.h"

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

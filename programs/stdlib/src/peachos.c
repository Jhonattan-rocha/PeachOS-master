#include "peachos.h"
#include "string/string.h"
#include "lib/ctype.h"

int peachos_getkey(void)
{
    return peachos_getkey_wait(0);
}

/* Bloqueia de verdade: o kernel tira o processo da fila até chegar tecla
 * (o original girava num laço chamando getkey sem parar). */
int peachos_getkeyblock(void)
{
    int key;
    do
    {
        key = peachos_getkey_wait(1);
    } while (key == 0);
    return key;
}

int peachos_terminal_readline(char* out, int max, bool output_while_typing)
{
    if (output_while_typing)
    {
        return peachos_readline(out, max, NULL);
    }

    int len = 0;
    for (;;)
    {
        char key = (char)peachos_getkeyblock();
        if (key == '\n' || key == '\r')
        {
            break;
        }
        if (key == '\b')
        {
            if (len > 0)
            {
                len--;
                if (output_while_typing)
                {
                    peachos_putchar('\b');
                }
            }
            continue;
        }
        if (!pl_isprint((unsigned char)key) || len >= max - 1)
        {
            continue;
        }
        out[len++] = key;
        if (output_while_typing)
        {
            peachos_putchar(key);
        }
    }
    out[len] = '\0';
    return len;
}

void* sbrk(int increment)
{
    int res = peachos_sbrk_raw(increment);
    return res < 0 ? (void*)-1 : (void*)res;
}

void peachos_exit(void)
{
    exit(0);
}

int peachos_system(struct command_argument* arguments)
{
    return peachos_system_flags(arguments, 0);
}

/*
 * Divide a linha em palavras e monta a lista encadeada que o kernel espera,
 * TODA NA PILHA. O original fazia um malloc de página inteira por palavra e
 * nunca liberava: o shell vazava memória a cada comando (U01).
 */
int peachos_system_run(const char* command)
{
    struct command_argument nodes[PEACHOS_MAX_ARGUMENTS];
    int count = 0;
    const char* p = command;

    while (*p && count < PEACHOS_MAX_ARGUMENTS)
    {
        while (*p == ' ')
        {
            p++;
        }
        if (!*p)
        {
            break;
        }
        size_t len = 0;
        while (p[len] && p[len] != ' ')
        {
            len++;
        }
        if (len >= sizeof(nodes[count].argument))
        {
            return -ENAMETOOLONG;
        }
        memcpy(nodes[count].argument, p, len);
        nodes[count].argument[len] = '\0';
        nodes[count].next = NULL;
        if (count > 0)
        {
            nodes[count - 1].next = &nodes[count];
        }
        count++;
        p += len;
    }

    if (count == 0)
    {
        return -EINVARG;
    }
    return peachos_system(&nodes[0]);
}

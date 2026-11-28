/*
 * hello — o "olá mundo" do PeachOS: mostra os argumentos recebidos.
 *
 *   hello um "dois tres" quatro
 */

#include "peachos.h"
#include "stdio/stdio.h"

int main(int argc, char** argv)
{
    printf("Ola do PeachOS! Sou o processo %d.\n", getpid());
    printf("Recebi %d argumento(s):\n", argc);
    for (int i = 0; i < argc; i++)
    {
        printf("  argv[%d] = \"%s\"\n", i, argv[i]);
    }
    return argc > 1 ? argc - 1 : 0;
}

/*
 * blank — demonstração de multitarefa (do curso).
 *
 * Escreve o próprio nome (ou o argumento) periodicamente. Rode dois ao
 * mesmo tempo em segundo plano para ver o escalonador alternando:
 *
 *   blank A &
 *   blank B &
 *   ps
 *   kill <pid>
 *
 * Em primeiro plano, Ctrl+C encerra.
 */

#include "peachos.h"
#include "stdio/stdio.h"

int main(int argc, char** argv)
{
    const char* label = argc > 1 ? argv[1] : argv[0];
    for (int i = 0;; i++)
    {
        printf("[%s %d] ", label, i);
        msleep(500);
    }
    return 0;
}

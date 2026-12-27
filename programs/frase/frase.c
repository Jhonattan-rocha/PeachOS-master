/*
 * frase — mostra um proverbio ao acaso.
 *
 *   frase       um proverbio qualquer
 *   frase N     o proverbio N (comeca do 0; util nos testes)
 *
 * Os proverbios estao em 0:/SHARE/frase/frases.txt, que vem de OUTRO pacote
 * (frase-dados). E o exemplo de dependencia do repositorio: `pkg install
 * frase` instala os dois, o de dados primeiro, e `pkg remove frase-dados`
 * e recusado enquanto o frase estiver instalado. Nenhum dos dois vem na
 * imagem: veja docs/conceitos/08-pacotes.md.
 */

#include "peachos.h"
#include "stdio/stdio.h"
#include "stdlib/stdlib.h"

#define FRASES     "0:/SHARE/frase/frases.txt"
#define MAX_FRASES 64

static char frases[MAX_FRASES][160];

int main(int argc, char** argv)
{
    FILE* f = fopen(FRASES, "r");
    if (!f)
    {
        printf("frase: %s nao existe (o pacote frase-dados foi removido?)\n", FRASES);
        return 1;
    }
    int count = 0;
    while (count < MAX_FRASES && fgets(frases[count], sizeof(frases[count]), f))
    {
        if (frases[count][0] != '\n' && frases[count][0] != '#')
        {
            count++;
        }
    }
    fclose(f);
    if (count == 0)
    {
        printf("frase: %s esta vazio\n", FRASES);
        return 1;
    }

    unsigned pick;
    if (argc > 1)
    {
        pick = (unsigned)atoi(argv[1]);
    }
    else
    {
        /* O relógio anda de 10 em 10 ms (timer a 100 Hz): uptime % 10 seria
         * sempre 0. O hash multiplicativo de Knuth espalha os bits. */
        pick = (uptime_ms() * 2654435761u) >> 16;
    }
    printf("%s", frases[pick % (unsigned)count]);
    return 0;
}

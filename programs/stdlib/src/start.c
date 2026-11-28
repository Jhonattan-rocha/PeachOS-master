#include "peachos.h"

extern int main(int argc, char** argv);

/* Chamado por start.asm. Devolve o retorno de main. */
int c_start(void);

int c_start(void)
{
    struct process_arguments arguments = { 0, 0 };
    peachos_process_get_arguments(&arguments);
    return main(arguments.argc, arguments.argv);
}

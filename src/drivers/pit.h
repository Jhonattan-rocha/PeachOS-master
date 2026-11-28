#ifndef PEACHOS_DRIVERS_PIT_H
#define PEACHOS_DRIVERS_PIT_H

/**
 * @file pit.h
 * @brief Temporizador programável 8253/8254 (PIT), canal 0 → IRQ 0.
 *
 * O PIT gera a interrupção periódica que move o escalonador (preempção)
 * e marca o tempo do sistema.
 */

#include <stdint.h>

/** Programa o canal 0 para disparar @p hz vezes por segundo. */
void pit_init(uint32_t hz);

/** Número de interrupções do timer desde o boot. */
uint32_t pit_ticks(void);

/** Milissegundos desde o boot. */
uint32_t pit_uptime_ms(void);

/** Chamado pelo tratador da IRQ 0. */
void pit_tick(void);

#endif

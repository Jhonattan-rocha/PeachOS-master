#ifndef PEACHOS_DRIVERS_PIC_H
#define PEACHOS_DRIVERS_PIC_H

/**
 * @file pic.h
 * @brief Controlador de interrupções 8259A (PIC), mestre e escravo.
 *
 * Cada PIC tem 8 linhas de IRQ. O escravo é ligado na IRQ 2 do mestre,
 * totalizando 15 IRQs utilizáveis. Por padrão a BIOS entrega as IRQs 0–7 nos
 * vetores 0x08–0x0F, que colidem com as exceções da CPU; por isso remapeamos:
 *
 *   IRQ 0–7  (mestre)  → vetores 0x20–0x27
 *   IRQ 8–15 (escravo) → vetores 0x28–0x2F
 *
 * Ao terminar de tratar uma IRQ é obrigatório enviar EOI ("end of
 * interrupt"); sem isso o PIC não entrega mais interrupções de prioridade
 * igual ou menor.
 */

#include <stdint.h>

#define PIC_IRQ_BASE      0x20
#define PIC_IRQ_COUNT     16

#define IRQ_TIMER         0
#define IRQ_KEYBOARD      1
#define IRQ_CASCADE       2
#define IRQ_COM1          4

/** Remapeia os dois PICs e mascara todas as IRQs (use pic_unmask depois). */
void pic_init(void);

/** Habilita a entrega de uma IRQ (0–15). */
void pic_unmask(uint8_t irq);

/** Desabilita a entrega de uma IRQ (0–15). */
void pic_mask(uint8_t irq);

/** Envia EOI para a IRQ informada (inclui o escravo quando irq >= 8). */
void pic_send_eoi(uint8_t irq);

/** Devolve 1 se o vetor de interrupção corresponde a uma IRQ do PIC. */
int pic_is_irq_vector(int vector);

#endif

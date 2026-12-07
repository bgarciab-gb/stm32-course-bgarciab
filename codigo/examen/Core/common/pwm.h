/* Core/common/pwm.h — Salida PWM: canal 3 de TIM4 en el pin PB8 (D15), 50 Hz, resolución de 1 us */
#ifndef PWM_H
#define PWM_H

#include <stdbool.h>
#include <stdint.h>

void     pwm_init(uint32_t pulse_us);           /* Configura TIM4_CH3 a 50 Hz y arranca con ese pulso (en us) */
bool     pwm_set_pulse_us(uint32_t pulse_us);   /* Cambia CCR3 (pulso en us, 0 = sin pulso); false si no cabe en 20 ms */
uint32_t pwm_get_pulse_us(void);                /* Último ancho de pulso configurado, en us */
uint32_t pwm_get_period_us(void);               /* Periodo de la señal: 20000 us */
bool     pwm_is_started(void);                  /* true si pwm_init() ya se llamó */

#endif

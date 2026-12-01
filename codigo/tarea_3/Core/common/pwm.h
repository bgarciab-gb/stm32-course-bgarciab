/* Core/common/pwm.h — Salida PWM: canal 4 de TIM4 en el pin PB9, frecuencia de 1 kHz */
#ifndef PWM_H 
#define PWM_H

#include <stdbool.h>
#include <stdint.h>

void     pwm_init(void);                        /* Configura el PWM e inicia la salida con Duty en 0 % */
bool     pwm_set_duty(uint32_t percent);        /* Cambia el duty (0..100); devuelve false si no se ha iniciado */
uint32_t pwm_get_duty(void);                    /* Devuelve el último porcentaje configurado */

#endif

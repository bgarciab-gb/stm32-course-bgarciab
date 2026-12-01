/*
 * stm32f4xx_it.c
 * Rutinas de atención a interrupciones (Interrupt Service Routines)
 * Author: Bleidy Carolina Garcia B. bgarciab@unal.edu.co
 */

#include "stm32f4xx_hal.h"

/* Declaración externa heredada del manejador de TIM3 (actualmente el manejo de TIM3 está en heartbeat.c) */
extern TIM_HandleTypeDef htim3;

/* Manejador de la interrupción SysTick (salta cada 1 ms) — requerido por la HAL para HAL_Delay(), HAL_GetTick() y timeouts */
void SysTick_Handler(void)
{
    HAL_IncTick(); // incrementa en 1 el contador global de milisegundos de la HAL
}

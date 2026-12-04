/**
 ******************************************************************************
 * @file           : main.c
 * @author         : Bleidy Carolina Garcia
 * @brief          : main program. Tarea 3: A partir de un proyecto inicial de parpadeo de LED (Blinky),
 * se desarrolla una interfaz de comandos UART en cuatro etapas.
 * El archivo main.c permanece fijo y contiene la inicialización
 * general del sistema. Cada etapa tiene su propio archivo app.c,
 * y CMake determina cuál aplicación se compila y ejecuta.
 ******************************************************************************
 * @attention
 *
 * Copyright (c) 2025 STMicroelectronics.
 * All rights reserved.
 *
 * This software is licensed under terms that can be found in the LICENSE file
 * in the root directory of this software component.
 * If no LICENSE file comes with this software, it is provided AS-IS.
 *
 ******************************************************************************
 */

 /* ========================== PINES ==========================
 *
 * Blinky LED de estado (LD2):
 *   PA5  --> controlado por TIM3 (heartbeat).
 *
 * Comunicación UART:
 *   PA2  --> USART2_TX (AF7): transmisión de datos.
 *   PA3  --> USART2_RX (AF7): recepción de datos.
 *
 * Señal PWM:
 *   PB9  --> TIM4_CH4 (AF2): salida PWM.
 *
 * ============================================================
 */
#include "stm32f4xx_hal.h" // librería HAL 
#include "system.h"        // SystemClock_Config y Error_Handler
#include "heartbeat.h"     // parpadeo LED de estado (TIM3)
#include "app.h"           // app_init y app_loop


//UART_HandleTypeDef huart2;

// static void SystemClock_Config(void); Ya está definida en system.h
//static void gpio_Init(void);
//static void usart2_Init(void);

/*
volatile uint8_t send_msg_flag = 0;
*/

int main(void)
{
    HAL_Init();             // inicializa la librería HAL
    SystemClock_Config();   // configura el reloj principal del sistema (16 MHz)
    heartbeat_init(250U);   /* configuración TIM11 para invertir el LED cada 250 ms*/
    app_init();             /* inicialización de la etapa (app) seleccionada */

    while (1) {
        app_loop();         /* ejecuta continuamente la lógica de la aplicación seleccionada */
    }
}


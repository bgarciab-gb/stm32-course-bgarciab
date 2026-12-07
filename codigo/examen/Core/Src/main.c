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
 * LED de estado (heartbeat, blink 250 ms):
 *   PH1  --> controlado por TIM11.
 *
 * Salida de reloj:
 *   PA8  --> MCO1 (D7, AF0): HSI, LSE o PLL con prescaler 1..5, elegido por comandos.
 *
 * Comunicación UART (por el ST-LINK, 115200 baudios, RX y TX por DMA1 streams 5 y 6):
 *   PA2  --> USART2_TX (AF7): transmisión de datos.
 *   PA3  --> USART2_RX (AF7): recepción de datos.
 *
 * Acelerómetro MPU-6050 (GY-521) por I2C1 a 400 kHz, AD0 a GND (dirección 0x68):
 *   PB6  --> I2C1_SCL (D10, AF4, open-drain). Pull-ups: las del GY-521.
 *   PB7  --> I2C1_SDA (CN7 pin 21, AF4, open-drain).
 *   PB0  --> INT del sensor (A3, EXTI0, flanco de subida): una muestra nueva cada 1 ms.
 *   (PB5 quedó libre: antes era el INT.)
 *
 * RTC DS1307 (0x68, EEPROM 0x50) y OLED SSD1306 (0x3C) por I2C2 a 100 kHz, bus compartido:
 *   PB10 --> I2C2_SCL (D6, AF4, open-drain).
 *   PB9  --> I2C2_SDA (D14, AF9, open-drain).
 *   Pull-ups: 4.7 kΩ de cada línea a 3V3 en la breadboard. El OLED transmite por DMA1 stream 7.
 *
 * PWM del servo MG996R (punto 7):
 *   PB8  --> TIM4_CH3 (D15, AF2).
 *
 * ============================================================
 */
#include "stm32f4xx_hal.h" // librería HAL 
#include "system.h"        // SystemClock_Config y Error_Handler
#include "heartbeat.h"     // parpadeo LED de estado (TIM11)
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
    SystemClock_Config();   // configura el reloj principal del sistema: HSI -> PLL -> 100 MHz
    heartbeat_init(250U);   /* configuración TIM11 para invertir el LED cada 250 ms*/
    app_init();             /* inicialización de la etapa (app) seleccionada */

    while (1) {
        app_loop();         /* ejecuta continuamente la lógica de la aplicación seleccionada */
    }
}


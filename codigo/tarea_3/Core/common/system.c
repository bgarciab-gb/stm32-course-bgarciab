/* Core/common/system.c */

/*
 * SystemClock_Config
 * Usa el oscilador interno HSI a 16 MHz.
 * Sin PLL — es la configuración de reloj más simple posible.
 */

#include "stm32f4xx_hal.h"
#include "system.h"

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef RCC_OscInitStruct = {0}; // estructura para configurar el oscilador, inicializada en cero
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0}; // estructura para configurar los relojes de los buses, inicializada en cero

    /* 1. El oscilador interno HSI ya viene encendido al reiniciar — se confirma y se usa */
    RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;    // se selecciona el oscilador HSI
    RCC_OscInitStruct.HSIState = RCC_HSI_ON;                     // se mantiene encendido el HSI (16 MHz)
    RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;// valor de calibración de fábrica por defecto
    RCC_OscInitStruct.PLL.PLLState = RCC_PLL_NONE;              // no se usa el PLL (multiplicador de frecuencia)
    HAL_RCC_OscConfig(&RCC_OscInitStruct);                             // aplica la configuración del oscilador

    /* 2. Se selecciona HSI como reloj del sistema (SYSCLK) — todos los divisores de bus en 1 */
    RCC_ClkInitStruct.ClockType = (RCC_CLOCKTYPE_SYSCLK |RCC_CLOCKTYPE_HCLK   |RCC_CLOCKTYPE_PCLK1  | RCC_CLOCKTYPE_PCLK2); // relojes a configurar: sistema, AHB, APB1 y APB2
    RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_HSI; // fuente de SYSCLK = HSI (16 MHz)
    RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;    /* HCLK  = 16 MHz (reloj del CPU y memoria) */
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;     /* APB1  = 16 MHz (bus de periféricos lentos: TIM3, TIM4, USART2) */
    RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;     /* APB2  = 16 MHz (bus de periféricos rápidos) */

    /* FLASH_LATENCY_0 = cero estados de espera (wait states), correcto para 16 MHz */
    HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0); // aplica los relojes y la latencia de la memoria Flash
}

void Error_Handler(void)
{
    __disable_irq();     /* Deshabilitar las interrupciones: blinky se detiene, señal visual de bloqueo CPU */
    while (1) {
        /* mantiene el programa dentro de Error_Handler; permite ver en qué parte del programa falló usando el debugger */
    }
}
/* Core/common/system.c */

/*
 * SystemClock_Config
 * Configura el reloj del sistema a 100 MHz:
 *   HSI (16 MHz) -> PLL (M=8, N=100, P=2) -> SYSCLK = 100 MHz
 *   AHB  (HCLK)  = 100 MHz
 *   APB1 (PCLK1) =  50 MHz (máximo permitido); timers de APB1 (TIM2-5) = 100 MHz
 *   APB2 (PCLK2) = 100 MHz
 */

#include "stm32f4xx_hal.h"
#include "system.h"

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};  // estructura para configurar los osciladores (HSI, PLL); {0} inicialmente llena de ceros
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};  // estructura para configurar SYSCLK y los divisores de los buses

    /* ---- Paso 1: preparar el regulador para 100 MHz ---- */
    __HAL_RCC_PWR_CLK_ENABLE();                                     // enciende el reloj del periférico PWR (para poder modificar sus registros)
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
    /* para trabajar hasta 100 MHz, el consumo de voltaje es mayor, por lo cual, se debe configurar el regulador en Scale 1. */

    /* ---- Paso 2: oscilador HSI y PLL ---- */
    RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;           // vamos a configurar el oscilador interno HSI
    RCC_OscInitStruct.HSIState = RCC_HSI_ON;                             // HSI encendido (16 MHz)
    RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;  // ajuste fino de fábrica del HSI
    RCC_OscInitStruct.PLL.PLLState  = RCC_PLL_ON;                        // encender el PLL (multiplicador de frecuencia)
    RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;                 // el PLL toma como entrada el HSI de 16 MHz
    RCC_OscInitStruct.PLL.PLLM = 8;                                      // divide la entrada: 16 MHz / 8 = 2 MHz (la entrada debe quedar entre 1 y 2 MHz)
    RCC_OscInitStruct.PLL.PLLN = 100;                                    // multiplica: 2 MHz x 100 = 200 MHz (oscilador interno del PLL, VCO)
    RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;                          // divide la salida: 200 MHz / 2 = 100 MHz -> esta señal será SYSCLK
    RCC_OscInitStruct.PLL.PLLQ = 4;                                      // salida para USB/SDIO (200/4 = 50 MHz); no se usa, pero PLLQ debe valer entre 2 y 15 (entero) por eso lo escribo (no puede quedar en 0)
    if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) {      // aplica la configuración y espera a que el PLL se estabilice
        Error_Handler();                                                 // si el PLL no arranca, se detiene aquí (el LED deja de parpadear)
    }

    /* ---- Paso 3: elegir SYSCLK y repartir el reloj a los buses ---- */
    RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK      // relojes a configurar: sistema y AHB...
                                | RCC_CLOCKTYPE_PCLK1  | RCC_CLOCKTYPE_PCLK2;    // ...y los dos buses de periféricos APB1 y APB2
    RCC_ClkInitStruct.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;  // SYSCLK sale del PLL -> 100 MHz
    RCC_ClkInitStruct.AHBCLKDivider  = RCC_SYSCLK_DIV1;          // HCLK = 100 / 1 = 100 MHz (CPU, memoria, DMA, GPIO)
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;            // APB1 = 100 / 2 = 50 MHz (su máximo); sus timers (TIM2-5) quedan en 100 MHz
    RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;            // APB2 = 100 / 1 = 100 MHz (su máximo es 100 MHz)
    if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_3) != HAL_OK) {  // aplica todo; la Flash necesita 3 ciclos de espera a 100 MHz
        Error_Handler();                                                       // si falla el cambio de reloj, se detiene aquí
    }
    /* HAL_RCC_ClockConfig también reajusta el SysTick, así que HAL_Delay() sigue contando milisegundos reales */
}

void Error_Handler(void)
{
    __disable_irq();     /* Deshabilitar las interrupciones: blinky se detiene, señal visual de bloqueo CPU */
    while (1) {
        /* mantiene el programa dentro de Error_Handler; permite ver en qué parte del programa falló usando el debugger */
    }
}

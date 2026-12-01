/* Core/common/heartbeat.c — Parpadeo automático del LED LD2 mediante interrupción de TIM3 */
#include "stm32f4xx_hal.h"
#include "heartbeat.h"
#include "system.h"

#define HB_TIM       TIM3          /* Periférico de temporizador usado para el heartbeat */
#define HB_TICK_HZ   10000U        /* El contador corre a 10 kHz: 1 tick = 0.1 ms */
#define HB_LED_PORT  GPIOA         /* Puerto del LED integrado */
#define HB_LED_PIN   GPIO_PIN_5    /* Pin PA5 corresponde al LED LD2 en la placa Nucleo */

static TIM_HandleTypeDef htim_hb;       /* static: solo este archivo puede acceder a la estructura del timer */
static volatile uint32_t hb_period_ms;  /* Guarda el periodo actual (en ms); volatile porque puede leerse/cambiarse en cualquier momento */

/* TIM3 --> bus APB1: su reloj es PCLK1,
   o 2 x PCLK1 cuando el preescaler de APB1 es distinto de 1. */
static uint32_t hb_timer_clock_hz(void)
{
    uint32_t pclk1 = HAL_RCC_GetPCLK1Freq(); // obtiene la frecuencia actual del bus APB1
    if ((RCC->CFGR & RCC_CFGR_PPRE1) == RCC_CFGR_PPRE1_DIV1) { // verifica si el divisor de APB1 es 1
        return pclk1; // si es 1, el reloj del timer es igual a PCLK1
    }
    return 2U * pclk1; // si el divisor no es 1, el hardware duplica la frecuencia para los timers
}

void heartbeat_init(uint32_t toggle_ms)
{
    GPIO_InitTypeDef gpio = {0}; // estructura para configurar el pin del LED

    /* 1. Señales de reloj: GPIOA para el LED, TIM3 para el temporizador */
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_TIM3_CLK_ENABLE();

    /* 2. Configuración del pin del LED (PA5 como salida push-pull) */
    gpio.Pin = HB_LED_PIN;          // selecciona el pin PA5
    gpio.Mode = GPIO_MODE_OUTPUT_PP; // salida digital push-pull (puede poner 0 V o 3.3 V)
    gpio.Pull = GPIO_NOPULL;         // sin resistencia pull-up ni pull-down
    gpio.Speed = GPIO_SPEED_FREQ_LOW; // velocidad baja, suficiente para un LED
    HAL_GPIO_Init(HB_LED_PORT, &gpio);// aplica la configuración al puerto GPIOA

    /* 3. Configuración de registros del temporizador TIM3 */
    hb_period_ms = toggle_ms; // guarda el periodo inicial solicitado
    htim_hb.Instance = HB_TIM; // asocia el manejador al periférico TIM3
    htim_hb.Init.Prescaler = (hb_timer_clock_hz() / HB_TICK_HZ) - 1U; // divide el reloj para contar a 10 kHz (se resta 1 porque el hardware suma 1)
    htim_hb.Init.CounterMode = TIM_COUNTERMODE_UP; // cuenta de forma ascendente (de 0 hasta Period)
    htim_hb.Init.Period = (toggle_ms * (HB_TICK_HZ / 1000U)) - 1U; // valor de auto-recarga (ARR): ticks necesarios para toggle_ms ms
    htim_hb.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1; // sin división adicional de reloj para muestreo
    htim_hb.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE; // los cambios en Period esperan al siguiente desbordamiento
    if (HAL_TIM_Base_Init(&htim_hb) != HAL_OK) { // inicializa TIM3 como base de tiempo
        Error_Handler(); // si falla, detiene el sistema
    }

    /* 4. Interrupción: primero se configura el NVIC y luego se arranca el timer con interrupción */
    HAL_NVIC_SetPriority(TIM3_IRQn, 3, 0); // asigna prioridad 3 a TIM3 (menor prioridad que la UART)
    HAL_NVIC_EnableIRQ(TIM3_IRQn);         // habilita la interrupción de TIM3 en el NVIC
    if (HAL_TIM_Base_Start_IT(&htim_hb) != HAL_OK) { // arranca el contador y habilita su interrupción de actualización
        Error_Handler();
    }
}

/* Cambia el periodo de parpadeo en ejecución; devuelve false si está fuera de rango */
bool heartbeat_set_period(uint32_t toggle_ms)
{
    if ((toggle_ms < HEARTBEAT_MIN_MS) || (toggle_ms > HEARTBEAT_MAX_MS)) {
        return false; // se rechaza si es muy rápido o muy lento: el latido debe seguir siendo visible
    }
    hb_period_ms = toggle_ms; // actualiza el valor almacenado
    __HAL_TIM_SET_AUTORELOAD(&htim_hb, (toggle_ms * (HB_TICK_HZ / 1000U)) - 1U); // actualiza el registro ARR del timer con el nuevo conteo
    return true;
}

/* Devuelve el periodo actual configurado (en milisegundos) */
uint32_t heartbeat_get_period(void)
{
    return hb_period_ms;
}

/* ---- Manejador de interrupción y callback de la HAL (sobrescriben funciones __weak) ---- */

/* Rutina de interrupción de TIM3: delega el manejo de banderas a la HAL */
void TIM3_IRQHandler(void)
{
    HAL_TIM_IRQHandler(&htim_hb); // limpia la bandera de interrupción y llama al callback correspondiente
}

/* Callback llamado por la HAL cada vez que el contador de TIM3 llega a su valor Period */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == HB_TIM) { // verifica que la interrupción provenga de TIM3
        HAL_GPIO_TogglePin(HB_LED_PORT, HB_LED_PIN); // invierte el estado del LED LD2 (encendido/apagado)
    }
}
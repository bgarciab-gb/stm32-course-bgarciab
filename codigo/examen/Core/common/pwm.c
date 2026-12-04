/* Core/common/pwm.c — Canal 4 de TIM4 en PB9, 1 kHz, ciclo de trabajo (duty) de 0 a 100 % */
#include "stm32f4xx_hal.h"
#include "pwm.h"
#include "system.h"

#define PWM_TICK_HZ      1000000U   /* El contador corre a 1 MHz: 1 tick = 1 us */
#define PWM_PERIOD_TICKS 1000U      /* 1000 ticks de 1 us = 1 ms = frecuencia de 1 kHz */

static TIM_HandleTypeDef htim_pwm;  /* static: solo este archivo puede modificar este manejador */
static bool pwm_started = false;    /* indica si pwm_init() ya fue ejecutada */
static uint32_t pwm_duty = 0U;      /* guarda el ciclo de trabajo actual en porcentaje (0..100) */

static uint32_t pwm_timer_clock_hz(void); // prototipo de la función auxiliar para obtener el reloj de TIM4

/* Configura el canal 4 de TIM4 como salida PWM de 1 kHz en PB9 e inicia en 0 %.
   Mismo orden que cualquier periférico: relojes, pin, base de tiempo, canal, arranque. */
void pwm_init(void)
{
    GPIO_InitTypeDef gpio = {0};      // estructura para configurar el pin PB9
    TIM_OC_InitTypeDef channel = {0}; // estructura para configurar el canal de comparación (Output Compare / PWM)

    /* 1. Señales de reloj: GPIOB para el pin PB9, TIM4 para el temporizador */
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_TIM4_CLK_ENABLE();

    /* 2. Pin: PB9 entregado al canal 4 de TIM4 mediante la función alternativa AF2 */
    gpio.Pin   = GPIO_PIN_9;          // selecciona el pin 9
    gpio.Mode = GPIO_MODE_AF_PP;     // función alternativa en modo push-pull
    gpio.Pull  = GPIO_NOPULL;         // sin resistencia pull-up ni pull-down
    gpio.Speed  = GPIO_SPEED_FREQ_LOW; // velocidad baja (1 kHz no requiere alta velocidad)
    gpio.Alternate = GPIO_AF2_TIM4;       // conecta PB9 con TIM4 en la tabla de funciones alternativas
    HAL_GPIO_Init(GPIOB, &gpio);          // aplica la configuración al puerto GPIOB

    /* 3. Base de tiempo: cuenta a 1 MHz desde 0 hasta 999, así cada periodo dura exactamente 1 ms */
    htim_pwm.Instance = TIM4; // asocia el manejador al periférico TIM4
    htim_pwm.Init.Prescaler = (pwm_timer_clock_hz() / PWM_TICK_HZ) - 1U; // divisor para obtener 1 MHz
    htim_pwm.Init.CounterMode = TIM_COUNTERMODE_UP; // cuenta hacia arriba
    htim_pwm.Init.Period = PWM_PERIOD_TICKS - 1U; // valor ARR = 999 (1000 pasos en total)
    htim_pwm.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1; // sin división adicional de reloj
    htim_pwm.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE; // habilita precarga del registro ARR
    if (HAL_TIM_PWM_Init(&htim_pwm) != HAL_OK) { // inicializa TIM4 en modo PWM
        Error_Handler();
    }

    /* 4. Canal 4: salida en alto mientras el contador sea menor que el valor de comparación (Pulse) */
    channel.OCMode = TIM_OCMODE_PWM1;        // modo PWM1: activo mientras contador < Pulse
    channel.Pulse = 0U;                     /* arranca en 0 % (siempre en bajo) */
    channel.OCPolarity = TIM_OCPOLARITY_HIGH;    // estado activo corresponde a nivel lógico alto (3.3 V)
    channel.OCFastMode = TIM_OCFAST_DISABLE;     // modo rápido deshabilitado (uso normal)
    if (HAL_TIM_PWM_ConfigChannel(&htim_pwm, &channel, TIM_CHANNEL_4) != HAL_OK) { // configura el canal 4
        Error_Handler();
    }

    /* 5. Arranque: no requiere interrupción, el hardware del timer maneja el pin por sí solo */
    if (HAL_TIM_PWM_Start(&htim_pwm, TIM_CHANNEL_4) != HAL_OK) { // inicia la generación de la señal PWM
        Error_Handler();
    }
    pwm_started = true; // marca que el PWM ya está activo
}

/* Cambia el ciclo de trabajo. Devuelve false si el valor está fuera de rango o si
   la salida nunca se inició (porque no se llamó a pwm_init() en esta aplicación). */
bool pwm_set_duty(uint32_t percent)
{
    if ((!pwm_started) || (percent > 100U)) { // valida que esté iniciado y dentro de 0..100
        return false;
    }
    pwm_duty = percent; // guarda el nuevo porcentaje
    __HAL_TIM_SET_COMPARE(&htim_pwm, TIM_CHANNEL_4, percent * (PWM_PERIOD_TICKS / 100U)); // actualiza CCR4 (10 ticks por cada 1 %)
    return true;
}

/* Devuelve el último ciclo de trabajo configurado, en porcentaje. */
uint32_t pwm_get_duty(void)
{
    return pwm_duty;
}

/* TIM4 está en APB1: su reloj es PCLK1, o 2 x PCLK1 cuando el preescaler de APB1 es distinto de 1. */
static uint32_t pwm_timer_clock_hz(void)
{
    uint32_t pclk1 = HAL_RCC_GetPCLK1Freq(); // consulta la frecuencia de APB1

    if ((RCC->CFGR & RCC_CFGR_PPRE1) == RCC_CFGR_PPRE1_DIV1) { // si el divisor de APB1 es 1
        return pclk1;
    }
    return 2U * pclk1; // si hay división en APB1, los timers reciben el doble de PCLK1
}

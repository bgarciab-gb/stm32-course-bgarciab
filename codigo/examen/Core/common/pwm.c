/* Core/common/pwm.c — Canal 3 de TIM4 en PB8 (D15): PWM de 50 Hz con resolución de 1 us para el servo
 *
 * Cálculo de la base de tiempo (lo que hay que saber explicar):
 *
 *   Reloj de TIM4: TIM4 está en APB1. APB1 = HCLK / 2 = 50 MHz, y como el preescaler de APB1
 *   es distinto de 1, el hardware duplica el reloj de sus timers: f_TIM = 2 x 50 MHz = 100 MHz.
 *
 *   1. Preescaler (PSC): quiero que cada cuenta dure 1 us (f_cnt = 1 MHz)
 *        f_cnt = f_TIM / (PSC + 1)  ->  PSC = 100 MHz / 1 MHz - 1 = 99
 *
 *   2. Periodo (ARR): el servo espera un pulso cada 20 ms (50 Hz)
 *        T = (ARR + 1) / f_cnt      ->  ARR = 20 ms x 1 MHz - 1 = 20000 - 1 = 19999
 *        Comprobación: 100 MHz / ((99 + 1) x (19999 + 1)) = 100e6 / 2e6 = 50 Hz
 *
 *   3. Ancho del pulso (CCR3): en modo PWM1 la salida está en alto mientras CNT < CCR3, así que
 *        t_alto = CCR3 / f_cnt = CCR3 x 1 us   ->  CCR3 = ancho del pulso en microsegundos
 *        Ejemplos: CCR3 = 500 -> 0.5 ms, CCR3 = 1500 -> 1.5 ms, CCR3 = 2500 -> 2.5 ms
 *        Duty = CCR3 / (ARR + 1): 1500 / 20000 = 7.5 %
 *
 *   ARR = 19999 cabe en los 16 bits de TIM4 (máximo 65535).
 */
#include "stm32f4xx_hal.h"
#include "pwm.h"
#include "system.h"

#define PWM_TICK_HZ      1000000U   /* el contador corre a 1 MHz: 1 cuenta = 1 us */
#define PWM_PERIOD_US    20000U     /* 20000 cuentas de 1 us = 20 ms = 50 Hz */

static TIM_HandleTypeDef htim_pwm;  /* static: solo este archivo puede modificar este manejador */
static bool pwm_started = false;    /* indica si pwm_init() ya fue ejecutada */
static uint32_t pwm_pulse_us = 0U;  /* ancho del pulso actual en us (0 = salida siempre en bajo) */

static uint32_t pwm_timer_clock_hz(void); // prototipo de la función auxiliar para obtener el reloj de TIM4

/* Configura el canal 3 de TIM4 como salida PWM de 50 Hz en PB8 con un pulso inicial de 'pulse_us'.
   Mismo orden que cualquier periférico: relojes, pin, base de tiempo, canal, arranque. */
void pwm_init(uint32_t pulse_us)
{
    GPIO_InitTypeDef gpio = {0};      // estructura para configurar el pin PB8
    TIM_OC_InitTypeDef channel = {0}; // estructura para configurar el canal de comparación (Output Compare / PWM)

    if (pulse_us >= PWM_PERIOD_US) {  // el pulso nunca puede durar más que el periodo
        pulse_us = 0U;
    }

    /* 1. Señales de reloj: GPIOB para el pin PB8, TIM4 para el temporizador */
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_TIM4_CLK_ENABLE();

    /* 2. Pin: PB8 entregado al canal 3 de TIM4 mediante la función alternativa AF2 */
    gpio.Pin       = GPIO_PIN_8;          // selecciona el pin 8
    gpio.Mode      = GPIO_MODE_AF_PP;     // función alternativa en modo push-pull
    gpio.Pull      = GPIO_NOPULL;         // sin resistencia pull-up ni pull-down
    gpio.Speed     = GPIO_SPEED_FREQ_LOW; // velocidad baja: 50 Hz no necesita flancos rápidos (menos ruido)
    gpio.Alternate = GPIO_AF2_TIM4;       // conecta PB8 con TIM4 en la tabla de funciones alternativas
    HAL_GPIO_Init(GPIOB, &gpio);          // aplica la configuración al puerto GPIOB

    /* 3. Base de tiempo: cuenta a 1 MHz desde 0 hasta 19999, así cada periodo dura 20 ms */
    htim_pwm.Instance               = TIM4;                                  // asocia el manejador al periférico TIM4
    htim_pwm.Init.Prescaler         = (pwm_timer_clock_hz() / PWM_TICK_HZ) - 1U; // PSC = 100 MHz / 1 MHz - 1 = 99
    htim_pwm.Init.CounterMode       = TIM_COUNTERMODE_UP;                    // cuenta hacia arriba
    htim_pwm.Init.Period            = PWM_PERIOD_US - 1U;                    // ARR = 19999 (20000 cuentas)
    htim_pwm.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;                // sin división adicional de reloj
    htim_pwm.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;         // ARR nuevo solo al final del periodo
    if (HAL_TIM_PWM_Init(&htim_pwm) != HAL_OK) { // inicializa TIM4 en modo PWM
        Error_Handler();
    }

    /* 4. Canal 3: salida en alto mientras CNT < CCR3. HAL_TIM_PWM_ConfigChannel también activa la
          precarga de CCR3 (OC3PE): un valor nuevo se aplica al empezar el siguiente periodo, así
          nunca sale un pulso cortado a la mitad. */
    channel.OCMode     = TIM_OCMODE_PWM1;      // modo PWM1: activo mientras contador < Pulse
    channel.Pulse      = pulse_us;             // CCR3 = ancho del pulso en us
    channel.OCPolarity = TIM_OCPOLARITY_HIGH;  // estado activo = nivel alto (3.3 V)
    channel.OCFastMode = TIM_OCFAST_DISABLE;   // modo rápido deshabilitado (uso normal)
    if (HAL_TIM_PWM_ConfigChannel(&htim_pwm, &channel, TIM_CHANNEL_3) != HAL_OK) { // configura el canal 3
        Error_Handler();
    }

    /* 5. Arranque: no requiere interrupción, el hardware del timer maneja el pin por sí solo */
    if (HAL_TIM_PWM_Start(&htim_pwm, TIM_CHANNEL_3) != HAL_OK) { // inicia la generación de la señal PWM
        Error_Handler();
    }
    pwm_pulse_us = pulse_us;
    pwm_started = true; // marca que el PWM ya está activo
}

/* Cambia el ancho del pulso (en us). 0 deja la salida siempre en bajo (sin pulsos).
   Devuelve false si el valor no cabe en el periodo o si pwm_init() no se ha llamado. */
bool pwm_set_pulse_us(uint32_t pulse_us)
{
    if ((!pwm_started) || (pulse_us >= PWM_PERIOD_US)) { // valida que esté iniciado y que el pulso quepa en 20 ms
        return false;
    }
    pwm_pulse_us = pulse_us; // guarda el nuevo ancho
    __HAL_TIM_SET_COMPARE(&htim_pwm, TIM_CHANNEL_3, pulse_us); // CCR3 = pulso en us (1 cuenta = 1 us)
    return true;
}

/* Devuelve el último ancho de pulso configurado, en us. */
uint32_t pwm_get_pulse_us(void)
{
    return pwm_pulse_us;
}

/* Devuelve el periodo de la señal, en us (20000). */
uint32_t pwm_get_period_us(void)
{
    return PWM_PERIOD_US;
}

/* true si la salida PWM ya se inició con pwm_init(). */
bool pwm_is_started(void)
{
    return pwm_started;
}

/* TIM4 está en APB1: su reloj es PCLK1, o 2 x PCLK1 cuando el preescaler de APB1 es distinto de 1. */
static uint32_t pwm_timer_clock_hz(void)
{
    uint32_t pclk1 = HAL_RCC_GetPCLK1Freq(); // consulta la frecuencia de APB1 (50 MHz)

    if ((RCC->CFGR & RCC_CFGR_PPRE1) == RCC_CFGR_PPRE1_DIV1) { // si el divisor de APB1 es 1
        return pclk1;
    }
    return 2U * pclk1; // si hay división en APB1, los timers reciben el doble de PCLK1: 100 MHz
}

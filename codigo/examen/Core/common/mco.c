/* Core/common/mco.c — MCO1 en PA8 (función alterna AF0)
 *
 * Camino de la señal dentro del RCC (Reference Manual RM0383, sección 6.2.10 y registro RCC_CFGR):
 *
 *   HSI ----\
 *   LSE -----+--> [ MUX: bits MCO1[1:0] ] --> [ prescaler: bits MCO1PRE[2:0] = /1../5 ] --> PA8
 *   PLL ----/
 *   (la cuarta entrada del MUX es el HSE; no se usa porque la Nucleo no trae ese cristal)
 *
 * La HAL hace las dos cosas con una sola función: HAL_RCC_MCOConfig(RCC_MCO1, fuente, divisor).
 * Esa función también configura PA8 (modo alterno AF0, velocidad muy alta), así que no hay que
 * llamar a HAL_GPIO_Init() a mano.
 *
 * Importante: para que una señal salga por MCO1 su oscilador tiene que estar ENCENDIDO.
 * HSI y PLL ya están encendidos (SystemClock_Config). El LSE se enciende aquí en mco_init().
 */
#include <string.h>
#include "stm32f4xx_hal.h"
#include "mco.h"

#define MCO_HSI_HZ   16000000U   /* HSI: oscilador RC interno */
#define MCO_LSE_HZ      32768U   /* LSE: cristal X2 de la Nucleo */

/* Tabla: posición = mco_src_t. Así se pasa de "nuestro" número a la constante de la HAL sin un switch */
static const uint32_t hal_source[MCO_SRC_COUNT] = {
    RCC_MCO1SOURCE_HSI, RCC_MCO1SOURCE_LSE, RCC_MCO1SOURCE_PLLCLK
};
static const char *const source_name[MCO_SRC_COUNT] = { "hsi", "lse", "pll" };

/* Tabla: posición = divisor (1..5). La posición 0 no se usa */
static const uint32_t hal_div[MCO_DIV_MAX + 1U] = {
    0U, RCC_MCODIV_1, RCC_MCODIV_2, RCC_MCODIV_3, RCC_MCODIV_4, RCC_MCODIV_5
};

static mco_src_t current_src = MCO_SRC_PLL;  /* fuente actual */
static uint32_t  current_div = 5U;           /* prescaler actual */
static bool      lse_ready = false;          /* true si el LSE arrancó en mco_init() */

static void mco_apply(void);

/* Enciende el LSE y deja MCO1 activo con PLL / 5 = 20 MHz. */
void mco_init(void)
{
    RCC_OscInitTypeDef osc = {0};

    /* 1. LSE (32.768 kHz). Vive en el "dominio de backup" (el mismo del RTC), que está protegido
          contra escritura: hay que habilitar el reloj de PWR y poner el bit DBP para poder encenderlo.
          (HAL_RCC_OscConfig también lo hace, pero así queda explícito.) */
    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();
    osc.OscillatorType = RCC_OSCILLATORTYPE_LSE;
    osc.LSEState       = RCC_LSE_ON;               /* cristal externo X2 */
    osc.PLL.PLLState   = RCC_PLL_NONE;             /* NO tocar el PLL: ya está generando SYSCLK */
    lse_ready = (HAL_RCC_OscConfig(&osc) == HAL_OK); /* espera a que el cristal oscile (puede tardar ~1-2 s) */

    /* 2. Selecciona fuente y prescaler por defecto y configura PA8 */
    current_src = MCO_SRC_PLL;
    current_div = 5U;
    mco_apply();
}

bool mco_set_source(mco_src_t src)
{
    if ((src >= MCO_SRC_COUNT) ||
        ((src == MCO_SRC_LSE) && !lse_ready)) {
        return false;   /* fuente inválida o su oscilador no está corriendo */
    }
    current_src = src;
    mco_apply();
    return true;
}

bool mco_set_div(uint32_t div)
{
    if ((div < MCO_DIV_MIN) || (div > MCO_DIV_MAX)) {
        return false;
    }
    current_div = div;
    mco_apply();
    return true;
}

mco_src_t mco_get_source(void) { return current_src; }
uint32_t  mco_get_div(void)    { return current_div; }

uint32_t mco_get_freq_hz(void)
{
    uint32_t src_hz;

    switch (current_src) {
    case MCO_SRC_HSI: src_hz = MCO_HSI_HZ; break;
    case MCO_SRC_LSE: src_hz = MCO_LSE_HZ; break;
    case MCO_SRC_PLL:
    default:          src_hz = HAL_RCC_GetSysClockFreq(); break; /* SYSCLK viene del PLL: 100 MHz */
    }
    return src_hz / current_div;
}

const char *mco_source_name(mco_src_t src)
{
    return (src < MCO_SRC_COUNT) ? source_name[src] : "?";
}

bool mco_parse_source(const char *text, mco_src_t *src)
{
    for (uint32_t i = 0U; i < (uint32_t)MCO_SRC_COUNT; i++) {
        if (strcmp(text, source_name[i]) == 0) {   /* 0 = las dos palabras son iguales */
            *src = (mco_src_t)i;
            return true;
        }
    }
    return false;
}

/* Escribe fuente + prescaler en RCC_CFGR (bits MCO1 y MCO1PRE) y configura PA8 como AF0. */
static void mco_apply(void)
{
    HAL_RCC_MCOConfig(RCC_MCO1, hal_source[current_src], hal_div[current_div]);
}

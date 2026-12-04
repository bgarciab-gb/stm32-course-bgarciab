/* Core/common/mco.h — Salida de reloj MCO1 (PA8): permite ver en el osciloscopio una señal interna del MCU */
#ifndef MCO_H
#define MCO_H

#include <stdbool.h>
#include <stdint.h>

/* Señales que se pueden sacar por MCO1 (ver RCC_CFGR, bits MCO1[1:0]) */
typedef enum {
    MCO_SRC_HSI = 0,    /* oscilador interno de 16 MHz            (MCO1 = 00) */
    MCO_SRC_LSE,        /* cristal externo de 32.768 kHz (X2)      (MCO1 = 01) */
    MCO_SRC_PLL,        /* salida principal del PLL = SYSCLK = 100 MHz (MCO1 = 11)
                           (MCO1 = 10 sería HSE: no se usa, la Nucleo no trae ese cristal) */
    MCO_SRC_COUNT       /* cantidad de fuentes (no es una fuente) */
} mco_src_t;

#define MCO_DIV_MIN     1U  /* prescaler mínimo de MCO1 (MCO1PRE = 0xx: sin división) */
#define MCO_DIV_MAX     5U  /* prescaler máximo de MCO1 (MCO1PRE = 111: divide por 5) */

void        mco_init(void);                      /* Configura PA8 como MCO1 y lo deja activo (PLL / 5 = 20 MHz) */
bool        mco_set_source(mco_src_t src);       /* Cambia la señal de MCO1; false si ese oscilador no arrancó */
bool        mco_set_div(uint32_t div);           /* Cambia el prescaler de MCO1 (1..5); false si está fuera de rango */
mco_src_t   mco_get_source(void);                /* Fuente actual */
uint32_t    mco_get_div(void);                   /* Prescaler actual */
uint32_t    mco_get_freq_hz(void);               /* Frecuencia esperada en PA8 = frecuencia de la fuente / prescaler */
const char *mco_source_name(mco_src_t src);      /* "hsi", "lse" o "pll" */
bool        mco_parse_source(const char *text, mco_src_t *src); /* Convierte "hsi"/"lse"/"pll" en mco_src_t */

#endif

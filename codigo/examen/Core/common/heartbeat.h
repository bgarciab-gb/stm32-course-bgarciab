/* Core/common/heartbeat.h — Control del LED de latido (heartbeat) usando el temporizador TIM11 (LED en PH1) */
#ifndef HEARTBEAT_H 
#define HEARTBEAT_H

#include <stdbool.h>
#include <stdint.h>

#define HEARTBEAT_MIN_MS    50U   /* Periodo mínimo permitido (en ms) para que el parpadeo sea visible */
#define HEARTBEAT_MAX_MS  5000U   /* Periodo máximo permitido (en ms) para el parpadeo */

void     heartbeat_init(uint32_t toggle_ms);        /* Inicializa TIM11 para hacer parpadear el LED cada toggle_ms milisegundos */
bool     heartbeat_set_period(uint32_t toggle_ms);  /* Permite modificar el periodo en ejecución; usada por el comando "blink" */
uint32_t heartbeat_get_period(void);                /* Devuelve el periodo actual de parpadeo (en ms) */

#endif
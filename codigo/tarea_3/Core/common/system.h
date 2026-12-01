/* Core/common/system.h — Declaracion de configuración de reloj y manejo de errores */
#ifndef SYSTEM_H 
#define SYSTEM_H

void SystemClock_Config(void); /* Configura el reloj principal del sistema (16 MHz) */
void Error_Handler(void);      /* Deshabilita interrupciones y entra en ciclo infinito ante un error fatal */

#endif
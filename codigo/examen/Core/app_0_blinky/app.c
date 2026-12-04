/* Core/app_0_blinky/app.c — Stage 0: sin UART todavía, solo prueba del LED heartbeat */
#include "app.h"

#include "stm32f4xx_hal.h"
#include "heartbeat.h"

/* Corre una sola vez al arrancar, después de configurar el reloj y el heartbeat */
void app_init(void)
{
    /*HAL_Delay(5000U);
    heartbeat_set_period(1000U);  probar el cambio de periodo tras 5 segundos */
}

/* Corre continuamente dentro del while(1) de main() */
void app_loop(void)
{
    /* No hace nada aquí: el parpadeo del LED se da por la interrupción de TIM3 (en heartbeat.c) */
}
/* Core/common/i2c_recover.h — Desbloquear un bus I2C que quedó "colgado"
 *
 * ¿Cuándo se cuelga un bus I2C?
 *   El esclavo (MPU, DS1307, OLED) maneja SDA durante sus bits de datos y su ACK. Si el STM32 se
 *   resetea, pierde alimentación un instante o un cable flojo mete un pulso falso justo en medio
 *   de un byte, el esclavo se queda esperando el resto del byte con SDA en 0. El STM32 ve SDA en 0,
 *   cree que otro maestro está usando el bus y deja el bit BUSY (I2C_SR2) en 1 para siempre.
 *   Desde ahí cualquier transacción falla. Ni el botón RESET lo arregla: el esclavo no se resetea.
 *
 * Cómo se arregla (procedimiento estándar, NXP UM10204 §3.1.16 "Bus clear"):
 *   1. Tomar SCL y SDA como GPIO open-drain.
 *   2. Dar hasta 9 pulsos de reloj en SCL: el esclavo termina el byte que tenía a medias y suelta SDA.
 *   3. Generar un STOP a mano (SDA sube mientras SCL está en alto): el esclavo vuelve a reposo.
 *   4. Resetear el periférico I2C del STM32 por RCC (borra el BUSY pegado) y configurarlo de nuevo.
 */
#ifndef I2C_RECOVER_H
#define I2C_RECOVER_H

#include <stdbool.h>
#include "stm32f4xx_hal.h"

/* Pasos 1 a 3. Deja los dos pines como GPIO en alto; luego hay que devolverlos a su función alterna.
   Devuelve true si al final SDA quedó libre (en 1). */
bool i2c_bus_clear(GPIO_TypeDef *port, uint16_t scl_pin, uint16_t sda_pin);

#endif /* I2C_RECOVER_H */

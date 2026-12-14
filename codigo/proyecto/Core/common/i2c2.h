/* Core/common/i2c2.h — Bus I2C2 para el OLED SSD1306 (0x3C)
 *
 * Conexión:
 *   OLED SCL -> PB10 (D6, AF4)     OLED SDA -> PB9 (D14, AF9)
 *   OLED VCC -> 3V3                OLED GND -> GND
 *   Pull-ups: 4.7 kΩ de PB10 a 3V3 y 4.7 kΩ de PB9 a 3V3, en la breadboard.
 *
 * El bus va a I2C2_SPEED_HZ (400 kHz, Fast mode). La imagen del OLED sale por DMA1 Stream 7 (canal 7 = I2C2_TX, RM0383 Table 27).
 */
#ifndef I2C2_H
#define I2C2_H

#include <stdbool.h>
#include <stdint.h>

/* Velocidad del bus. 400000 = Fast mode (unas 30-40 imágenes/s en el OLED).
   Si la placa da errores (comando oled: "errors" sube), volver a 100000 = Standard mode (~10 imágenes/s).
   Límites: STM32F411 hasta 400 kHz (RM0383 §18.2); SSD1306 t_cycle >= 2,5 us -> 400 kHz. */
#define I2C2_SPEED_HZ   400000U

void     i2c2_Init(void);                                   /* relojes, PB10/PB9, I2C2 a I2C2_SPEED_HZ y DMA1 Stream 7 */
uint8_t  i2c2_ScanBus(uint8_t *found, uint8_t max_found);   /* devuelve cuántas direcciones respondieron ACK */
bool     i2c2_is_busy(void);                                /* true mientras el DMA está enviando */
bool     i2c2_wait_free(uint32_t timeout_ms);               /* espera a que termine el envío por DMA en curso */
bool     i2c2_is_device_ready(uint8_t addr7);               /* ¿responde con ACK? */
void     i2c2_recover(void);                                /* bus clear + reset de I2C2 y su DMA */
uint32_t i2c2_recovery_count(void);                         /* veces que se desbloqueó el bus desde el arranque */
bool     i2c2_mem_write(uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len);      /* bloqueante */
bool     i2c2_mem_write_dma(uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len);  /* no bloqueante */

#endif /* I2C2_H */

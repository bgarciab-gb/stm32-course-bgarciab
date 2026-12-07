/* Core/common/ds1307.h — Bus I2C2 (DS1307 + OLED) y reloj de tiempo real DS1307 (módulo Tiny RTC)
 *
 * Conexión:
 *   Tiny RTC VCC -> +5V (el DS1307 necesita 4.5..5.5 V)   Tiny RTC GND -> GND
 *   Tiny RTC SCL -> PB10 (D6)    Tiny RTC SDA -> PB9 (D14)
 *   OLED SCL y SDA a los mismos PB10 y PB9 (el bus es compartido).
 *   Pull-ups: 4.7 kΩ de PB10 a 3V3 y 4.7 kΩ de PB9 a 3V3, en la breadboard. Las del Tiny RTC
 *   se quitaron: así el bus queda a 3.3 V aunque el módulo se alimente con 5 V.
 *   Batería puesta: sin ella el DS1307 puede no responder por I2C.
 *
 * El bus I2C2 va a 100 kHz (máximo del DS1307) y lo comparte el OLED (0x3C).
 * En el mismo módulo hay una EEPROM AT24C32 en 0x50: también aparece en i2c_scan 2.
 */
#ifndef DS1307_H
#define DS1307_H

#include <stdbool.h>
#include <stdint.h>

#define DS1307_ADDR_7BIT      0x68U   /* fija, no se puede cambiar (igual a la del MPU, por eso va en otro bus) */

/* Registros (datasheet DS1307, "Timekeeper Registers"). Todos en BCD. */
#define DS1307_REG_SECONDS    0x00U   /* bit 7 = CH (Clock Halt), bits 6:0 = segundos 00..59 */
#define DS1307_REG_MINUTES    0x01U   /* 00..59 */
#define DS1307_REG_HOURS      0x02U   /* bit 6 = 12/24 h (usamos 0 = 24 h), bits 5:0 = horas 00..23 */
#define DS1307_REG_DAY        0x03U   /* día de la semana 1..7 (1 = lunes, lo decidimos nosotros) */
#define DS1307_REG_DATE       0x04U   /* día del mes 01..31 */
#define DS1307_REG_MONTH      0x05U   /* 01..12 */
#define DS1307_REG_YEAR       0x06U   /* 00..99 (año 2000 + valor) */

/* Fecha y hora en binario normal (no BCD): la conversión se hace dentro de ds1307.c */
typedef struct {
    uint8_t seconds;      /* 0..59 */
    uint8_t minutes;      /* 0..59 */
    uint8_t hours;        /* 0..23 */
    uint8_t day_of_week;  /* 1..7 (1 = lunes) */
    uint8_t date;         /* 1..31 */
    uint8_t month;        /* 1..12 */
    uint8_t year;         /* 0..99 */
    bool    running;      /* true si CH = 0 (el oscilador de 32.768 kHz está contando) */
} ds1307_time_t;

/* ---- Bus I2C2 ---- */
void    i2c2_Init(void);                                   /* relojes, PB10/PB9, I2C2 a 100 kHz y DMA1 Stream 7 */
uint8_t i2c2_ScanBus(uint8_t *found, uint8_t max_found);   /* devuelve cuántas direcciones respondieron ACK */
bool    i2c2_is_busy(void);                                /* true mientras el DMA está enviando */
bool    i2c2_wait_free(uint32_t timeout_ms);               /* espera a que termine el envío por DMA en curso */
bool    i2c2_is_device_ready(uint8_t addr7);
void    i2c2_recover(void);                                /* bus clear + reset de I2C2 y su DMA */
uint32_t i2c2_recovery_count(void);               /* ¿responde con ACK? */
bool    i2c2_mem_write(uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len);      /* bloqueante */
bool    i2c2_mem_write_dma(uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len);  /* no bloqueante */

/* ---- DS1307 ---- */
bool ds1307_is_present(void);                              /* true si responde con ACK en 0x68 */
bool ds1307_is_running(void);                              /* true si responde y CH = 0 */
bool ds1307_read(ds1307_time_t *t);                        /* lee 0x00..0x06 en una sola ráfaga */
bool ds1307_set_time(uint8_t hours, uint8_t minutes, uint8_t seconds);   /* escribe y arranca (CH = 0), 24 h */
bool ds1307_set_date(uint8_t date, uint8_t month, uint8_t year, uint8_t day_of_week);

#endif /* DS1307_H */

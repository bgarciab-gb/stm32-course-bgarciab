/* Core/common/mpu6050.h — Bus I2C1 y acelerómetro MPU-6050 (módulo GY-521)
 *
 * Conexión:
 *   GY-521 VCC -> 3V3     GY-521 GND -> GND
 *   GY-521 SCL -> PB6 (D10)   GY-521 SDA -> PB7 (CN7 pin 21)
 *   (antes PB8/PB9: se movió para dejar PB9 a I2C2 y PB8 al PWM del servo)
 *   GY-521 AD0 -> GND  (dirección 0x68)
 *   GY-521 INT -> PB0 (A3)   pulso de 50 µs cada vez que hay una muestra nueva (1 kHz)
 *
 * Cómo fluyen los datos (punto 6):
 *
 *   MPU INT (1 kHz) -> EXTI0 (PB0) -> lectura I2C por interrupción (6 bytes desde 0x3B)
 *        -> "última muestra" (mpu6050_get_latest): la usan el comando accel y la OLED
 *        -> si hay una captura activa: arreglos x[512], y[512], z[512] (mpu6050_capture_*)
 */
#ifndef MPU6050_H
#define MPU6050_H

#include <stdbool.h>
#include <stdint.h>

#define MPU6050_ADDR_7BIT       0x68U   /* AD0 = GND. Con AD0 = 3V3 sería 0x69 */
#define MPU6050_WHO_AM_I_VALUE  0x68U   /* lo que debe responder el registro WHO_AM_I */

/* Registros que usamos (Register Map Rev 4.2) */
#define MPU6050_REG_SMPLRT_DIV    0x19U /* §4.2:  tasa = 1 kHz / (1 + SMPLRT_DIV) con el DLPF activo */
#define MPU6050_REG_CONFIG        0x1AU /* §4.3:  DLPF_CFG (filtro digital pasa-bajos) */
#define MPU6050_REG_ACCEL_CONFIG  0x1CU /* §4.5:  rango del acelerómetro (AFS_SEL, bits 4:3) */
#define MPU6050_REG_INT_PIN_CFG   0x37U /* §4.15: cómo se comporta el pin INT */
#define MPU6050_REG_INT_ENABLE    0x38U /* §4.16: qué eventos activan el pin INT */
#define MPU6050_REG_ACCEL_XOUT_H  0x3BU /* §4.17: primer byte de los 6 de aceleración */
#define MPU6050_REG_PWR_MGMT_1    0x6BU /* §4.28: reset, sleep y fuente de reloj */
#define MPU6050_REG_WHO_AM_I      0x75U /* §4.32: identidad del chip */

#define MPU6050_ACCEL_LSB_PER_G   16384 /* sensibilidad con ±2 g (AFS_SEL = 0) */
#define MPU6050_SAMPLE_RATE_HZ    1000U /* tasa configurada en mpu6050_init() */
#define MPU6050_CAPTURE_LEN       512U  /* muestras por eje en cada captura (punto 6B) */

/* Una muestra de aceleración en cuentas crudas.
   int16_t porque el sensor entrega complemento a dos: puede ser negativa. */
typedef struct {
    int16_t x;
    int16_t y;
    int16_t z;
} mpu6050_accel_t;

/* Contadores del muestreo, para comprobar que de verdad llegan 1000 muestras por segundo */
typedef struct {
    uint32_t rate_hz;      /* muestras guardadas en el último segundo completo */
    uint32_t total;        /* muestras desde el arranque */
    uint32_t lost;         /* pulsos INT válidos que llegaron con la lectura anterior aún en curso */
    uint32_t noise;        /* flancos en PB0 a menos de 500 µs del anterior: ruido, no son muestras */
    uint32_t i2c_errors;   /* lecturas por interrupción que fallaron */
    uint32_t recoveries;   /* veces que mpu6050_poll() tuvo que desbloquear y reiniciar I2C1 */
} mpu6050_stats_t;

/* ---- Bus I2C1 ---- */
void    i2c1_Init(void);                                   /* relojes, PB6/PB7, I2C1 a 400 kHz y sus interrupciones */
uint8_t i2c1_ScanBus(uint8_t *found, uint8_t max_found);   /* devuelve cuántas direcciones respondieron ACK */

/* ---- MPU-6050: configuración y acceso directo (bloqueante) ----
   Si el muestreo está corriendo, estas funciones lo pausan un momento y lo reanudan solas. */
bool    mpu6050_init(void);                                /* reset, despertar, ±2 g, 1 kHz, INT y arranca el muestreo */
bool    mpu6050_is_ready(void);                            /* true si mpu6050_init() terminó bien */
uint8_t mpu6050_get_who_am_i(void);                        /* valor leído en el último mpu6050_init() */
bool    mpu6050_read_reg(uint8_t reg, uint8_t *value);     /* lee 1 registro */
bool    mpu6050_write_reg(uint8_t reg, uint8_t value);     /* escribe 1 registro */
bool    mpu6050_read_accel(mpu6050_accel_t *accel);        /* lee X, Y, Z con una ráfaga bloqueante */
int32_t mpu6050_raw_to_mg(int16_t raw);                    /* cuentas crudas -> mili-g (1 g = 1000 mg) */

/* ---- Muestreo continuo a 1 kHz (punto 6A) ---- */
bool    mpu6050_get_latest(mpu6050_accel_t *accel);        /* última muestra; false si no llega ninguna hace 100 ms */
void    mpu6050_get_stats(mpu6050_stats_t *stats);
void    mpu6050_poll(void);                                /* vigilante: reinicia I2C1 y el MPU si el muestreo se cae */

/* ---- Captura de 512 muestras por eje (punto 6B) ---- */
bool     mpu6050_capture_start(void);                      /* empieza a llenar los arreglos; false si no hay muestreo */
bool     mpu6050_capture_busy(void);                       /* true mientras se están llenando */
uint16_t mpu6050_capture_count(void);                      /* cuántas posiciones están llenas (0..512) */
bool     mpu6050_capture_get(uint16_t index, mpu6050_accel_t *accel);   /* lee la posición 'index' */

#endif /* MPU6050_H */

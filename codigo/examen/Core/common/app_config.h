/* Core/common/app_config.h — Tablero de módulos de la aplicación (qué partes se compilan)
 *
 * Este archivo lo uso como un "tablero de breakers": cada línea enciende (1) o apaga (0)
 * un módulo completo ANTES de compilar. No tiene nada que ver con las interrupciones (ISR);
 * esas viven en stm32f4xx_it.c y en app.c.
 *
 * ¿Cómo funciona? El preprocesador lee estos #define antes que el compilador. En los .c
 * escribo bloques así:
 *
 *     #if APP_USE_MPU6050
 *         ... código del acelerómetro ...
 *     #endif
 *
 * Si el valor es 1, ese código se compila. Si es 0, el preprocesador lo borra como si
 * nunca lo hubiera escrito: no ocupa memoria ni se ejecuta.
 *
 * ¿Para qué me sirve? Si algo falla (por ejemplo, el sensor no está conectado), puedo
 * apagar ese módulo cambiando un solo número y comprobar que el resto (UART, heartbeat,
 * MCO) sigue funcionando. Con todos los módulos en 1 funcionan todos al mismo tiempo.
 *
 * Por qué no lo puse en app.h: app.h solo declara app_init() y app_loop(), que comparten
 * todas las etapas. Aquí va la configuración propia del examen, separada.
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/* Punto 6: acelerómetro MPU-6050 (módulo GY-521) por I2C1 a 400 kHz.
 *   PB6 = SCL (D10), PB7 = SDA (CN7 pin 21), AD0 a GND -> dirección 0x68.
 *   PB0 = INT (A3): el sensor avisa cada muestra nueva; el STM32 la lee por interrupción (1 kHz).
 * 1 = se inicia en app_init() y se activan los comandos i2c_scan, mpu_init, mpu_id, mpu_reg, accel,
 *     mpu_rate, capture y send.
 * 0 = el módulo no se compila; esos comandos responden "mpu6050 disabled". */
#define APP_USE_MPU6050     1

/* Punto 4: reloj de tiempo real DS1307 (módulo Tiny RTC) por I2C2, en su propio bus a 100 kHz.
 *   PB10 = SCL (D6), PB9 = SDA (D14), VCC a +5V, GND a GND. Dirección 0x68 (la EEPROM del módulo es 0x50).
 *   Pull-ups: 4.7 kΩ de PB10 a 3V3 y de PB9 a 3V3 en la breadboard (las del módulo se quitaron).
 *   Bus separado porque el DS1307 solo admite 100 kHz y el MPU necesita 400 kHz para muestrear a 1 kHz.
 * 1 = se inicia I2C2 en app_init() y se activan rtc_set_time, rtc_set_date, rtc_get y rtc_newyear.
 * 0 = el módulo no se compila; esos comandos responden "rtc disabled". */
#define APP_USE_RTC         1

/* Punto 8: OLED 0.96" 128x64 (GME12864, SSD1306) en I2C2, dirección 0x3C, mismo bus que el DS1307.
 *   SCL = PB10 (D6), SDA = PB9 (D14), VCC a 3V3, GND a GND.
 *   La imagen se envía por DMA (DMA1 Stream 7, canal 7) sin detener el muestreo ni la UART.
 * 1 = se inicia en app_init(), se redibuja desde app_loop() y se activa el comando oled.
 * 0 = el módulo no se compila; oled responde "oled disabled".
 * Necesita APP_USE_RTC = 1 porque el bus I2C2 se configura en ds1307.c. */
#define APP_USE_OLED        1

#if APP_USE_OLED && !APP_USE_RTC
#error "APP_USE_OLED necesita APP_USE_RTC = 1: el bus I2C2 se configura en ds1307.c"
#endif

#endif /* APP_CONFIG_H */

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
 * apagar ese módulo cambiando un solo número y comprobar que el resto (UART, heartbeat)
 * sigue funcionando. Con todos los módulos en 1 funcionan todos al mismo tiempo.
 * Los interruptores de los botones, el buzzer y los LEDs de vidas los agrego cuando haga cada módulo.
 *
 * Por qué no lo puse en app.h: app.h solo declara app_init() y app_loop(). Aquí va la
 * configuración propia del Breakout, separada.
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/* Acelerómetro MPU-6050 (módulo GY-521) por I2C1 a 400 kHz: controla la paleta inclinando la placa.
 *   PB6 = SCL (D10), PB7 = SDA (CN7 pin 21), AD0 a GND -> dirección 0x68.
 *   PB0 = INT (A3): el sensor avisa cada muestra nueva; el STM32 la lee por interrupción (1 kHz).
 * 1 = se inicia en app_init() y se activan los comandos i2c_scan, mpu_init, mpu_id, accel y mpu_rate.
 * 0 = el módulo no se compila; esos comandos responden "mpu6050 disabled". */
#define APP_USE_MPU6050     1

/* OLED 0.96" 128x64 (GME12864, SSD1306) en I2C2, dirección 0x3C: la pantalla del juego.
 *   SCL = PB10 (D6), SDA = PB9 (D14), VCC a 3V3, GND a GND.
 *   La imagen se envía por DMA (DMA1 Stream 7, canal 7) sin detener el muestreo ni la UART.
 * 1 = se inicia I2C2 (i2c2.c) y el OLED en app_init(), se redibuja desde app_loop() y se activa
 *     el comando oled (e i2c_scan 2).
 * 0 = el módulo no se compila; oled responde "oled disabled". */
#define APP_USE_OLED        1

#endif /* APP_CONFIG_H */

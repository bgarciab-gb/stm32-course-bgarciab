/* Core/common/commands.c — Qué hace cada comando; no hay código de UART en este archivo */
#include <stdio.h>
#include <stdlib.h>
#include "stm32f4xx_hal.h"
#include "commands.h"
#include "heartbeat.h"
#include "servo.h"     /* punto 7: servomotor MG996R en PB8 (TIM4_CH3) */
#include "mco.h"
#include "app_config.h"     /* APP_USE_MPU6050 / APP_USE_RTC: enciende o apaga grupos de comandos */
#include <string.h>
#if APP_USE_MPU6050
#include "mpu6050.h"
#endif
#if APP_USE_RTC
#include "ds1307.h"
#endif
#if APP_USE_OLED
#include "oled.h"
#include "display.h"
#endif

/* Prototipos de funciones que ejecutan los comandos con argumentos */
static void cmd_servo(const cmd_t *cmd, char *reply, size_t size);
static void cmd_servo_us(const cmd_t *cmd, char *reply, size_t size);
static void cmd_servo_sweep(const cmd_t *cmd, char *reply, size_t size);
static void servo_status(char *reply, size_t size);
static bool parse_u32(const char *text, uint32_t min, uint32_t max, uint32_t *out);
static void cmd_mco_status(char *reply, size_t size);
static void format_freq(uint32_t hz, char *out, size_t size);
static void cmd_mco_source(const cmd_t *cmd, char *reply, size_t size);
static void cmd_mco_div(const cmd_t *cmd, char *reply, size_t size);
#if APP_USE_MPU6050
static void cmd_i2c_scan(const cmd_t *cmd, char *reply, size_t size);
static void cmd_mpu_init(char *reply, size_t size);
static void cmd_mpu_id(char *reply, size_t size);
static void cmd_accel(char *reply, size_t size);
static void format_mg(int32_t mg, char *out, size_t size);
static void cmd_mpu_rate(char *reply, size_t size);
static void cmd_capture(char *reply, size_t size);
static void cmd_send(char *reply, size_t size);
static bool send_poll(char *reply, size_t size, bool *finished);

/* Estado de "send": commands_poll() entrega una línea de la captura en cada llamada */
static bool     send_active = false;    /* true mientras se están imprimiendo las muestras */
static uint16_t send_index  = 0U;       /* siguiente muestra a imprimir */
static uint16_t send_total  = 0U;       /* cuántas muestras tiene la captura que se imprime */
static bool     send_header = false;    /* true: la próxima línea es el encabezado "x_g,y_g,z_g" */
#endif
#if APP_USE_RTC
/* Vigilancia de rtc_newyear: app_loop() llama a commands_poll() y este estado recuerda por dónde va */
#define RTC_WATCH_POLL_MS   20U     /* cada cuánto se lee el DS1307 (resolución de la medición) */
#define RTC_WATCH_EDGES     11U     /* 11 cambios de segundo = 10 s medidos entre el primero y el último */
static bool     watch_active = false;   /* true mientras se está mostrando el paso de año */
static uint8_t  watch_last_sec;         /* último segundo leído, para detectar el cambio */
static uint8_t  watch_edges;            /* cuántos cambios de segundo se han visto */
static uint32_t watch_first_tick;       /* HAL_GetTick() en el primer cambio de segundo */
static uint32_t watch_last_poll;        /* HAL_GetTick() de la última lectura */
static void cmd_rtc_set_time(const cmd_t *cmd, char *reply, size_t size);
static void cmd_rtc_set_date(const cmd_t *cmd, char *reply, size_t size);
static void cmd_rtc_get(char *reply, size_t size);
static void cmd_rtc_newyear(char *reply, size_t size);
static void format_rtc(const ds1307_time_t *t, char *out, size_t size);
static bool parse_dec(const char *text, uint32_t min, uint32_t max, uint8_t *out);
#endif
#if APP_USE_OLED
static void cmd_oled(const cmd_t *cmd, char *reply, size_t size);
#endif

/* Ejecuta un comando ya analizado y escribe su respuesta en reply (una sola línea).
   Usar enum + switch hace cada llamada directa: no requiere punteros a función. */
void commands_execute(const cmd_t *cmd, char *reply, size_t size)
{
    if (cmd->too_many_args) { // si el parser detectó más argumentos de los permitidos
        (void)snprintf(reply, size, "error: too many arguments"); // void indica que se descarta el valor devuelto por snprintf
        return;
    }
#if APP_USE_RTC
    watch_active = false;   /* cualquier comando nuevo detiene la vigilancia de rtc_newyear */
#endif
#if APP_USE_MPU6050
    send_active = false;    /* cualquier comando nuevo detiene un "send" a medias */
#endif
    switch (cmd->id) {
    case CMD_HELP: // muestra los comandos disponibles
        (void)snprintf(reply, size,
                       "general: help, info\r\n"
                       "mco:     mco, mco_source <hsi|lse|pll>, mco_div <1..5>\r\n"
                       "servo:   servo [0..%u], servo_us <%u..%u>, servo_sweep <0..%u deg/s>, servo_off\r\n"
                       "mpu6050: i2c_scan [1|2], mpu_init, mpu_id, accel, mpu_rate, capture, send\r\n"
                       "rtc:     rtc_set_time <hh> <mm> <ss>, rtc_set_date <dd> <mm> <yy> <dow 1=mon>, rtc_get, rtc_newyear\r\n"
                       "oled:    oled [accel|rtc]",   /* ~390 caracteres: cabe en reply[400] de app.c */
                       SERVO_MAX_DEG, SERVO_MIN_US, SERVO_MAX_US, SERVO_MAX_SPEED);
        break;
    case CMD_INFO: // reporta el periodo actual del LED heartbeat
        (void)snprintf(reply, size, "blink %lu ms", (unsigned long)heartbeat_get_period());
        break;
    case CMD_SERVO: // mueve el servo a un ángulo, o sin argumento muestra su estado
        cmd_servo(cmd, reply, size);
        break;
    case CMD_SERVO_US: // escribe el ancho del pulso directamente (calibración)
        cmd_servo_us(cmd, reply, size);
        break;
    case CMD_SERVO_SWEEP: // barrido automático 0 <-> 180 grados, lo avanza app_loop()
        cmd_servo_sweep(cmd, reply, size);
        break;
    case CMD_SERVO_OFF: // sin pulsos: el servo queda suelto
        servo_off();
        servo_status(reply, size);
        break;
    case CMD_MCO: // estado actual de MCO1
        cmd_mco_status(reply, size);
        break;
    case CMD_MCO_SOURCE: // cambia la señal que sale por MCO1
        cmd_mco_source(cmd, reply, size);
        break;
    case CMD_MCO_DIV: // cambia el prescaler de MCO1
        cmd_mco_div(cmd, reply, size);
        break;
#if APP_USE_MPU6050
    case CMD_I2C_SCAN: // ¿quién responde en el bus I2C1?
        cmd_i2c_scan(cmd, reply, size);
        break;
    case CMD_MPU_INIT: // reinicia y despierta el sensor
        cmd_mpu_init(reply, size);
        break;
    case CMD_MPU_ID: // lee WHO_AM_I
        cmd_mpu_id(reply, size);
        break;
    case CMD_ACCEL: // la última muestra de X, Y, Z
        cmd_accel(reply, size);
        break;
    case CMD_MPU_RATE: // ¿llegan 1000 muestras por segundo?
        cmd_mpu_rate(reply, size);
        break;
    case CMD_CAPTURE: // llena los arreglos de 512
        cmd_capture(reply, size);
        break;
    case CMD_SEND: // imprime la captura en CSV
        cmd_send(reply, size);
        break;
#else
    case CMD_I2C_SCAN: // con APP_USE_MPU6050 = 0 los comandos existen pero avisan que el módulo está apagado
    case CMD_MPU_INIT:
    case CMD_MPU_ID:
    case CMD_ACCEL:
    case CMD_MPU_RATE:
    case CMD_CAPTURE:
    case CMD_SEND:
        (void)snprintf(reply, size, "error: mpu6050 disabled in app_config.h");
        break;
#endif
#if APP_USE_RTC
    case CMD_RTC_SET_TIME: // pone la hora y arranca el oscilador (CH = 0)
        cmd_rtc_set_time(cmd, reply, size);
        break;
    case CMD_RTC_SET_DATE: // pone la fecha
        cmd_rtc_set_date(cmd, reply, size);
        break;
    case CMD_RTC_GET: // lee fecha y hora: repetirlo muestra que los segundos avanzan
        cmd_rtc_get(reply, size);
        break;
    case CMD_RTC_NEWYEAR: // prueba del calendario: 31/12/2026 23:59:55 -> 01/01/2027 en vivo
        cmd_rtc_newyear(reply, size);
        break;
#else
    case CMD_RTC_SET_TIME:
    case CMD_RTC_SET_DATE:
    case CMD_RTC_GET:
    case CMD_RTC_NEWYEAR:
        (void)snprintf(reply, size, "error: rtc disabled in app_config.h");
        break;
#endif
#if APP_USE_OLED
    case CMD_OLED: // cambia la pantalla del OLED, o sin argumento muestra su estado
        cmd_oled(cmd, reply, size);
        break;
#else
    case CMD_OLED:
        (void)snprintf(reply, size, "error: oled disabled in app_config.h");
        break;
#endif
    case CMD_UNKNOWN: // comando no encontrado en la tabla
    default:
        (void)snprintf(reply, size, "error: unknown command '%s' (type help)", cmd->name);
        break;
    }
}

/* ---- Servo (punto 7) -------------------------------------------------------------- */

/* "servo [deg]": sin argumento muestra el estado; con argumento (0..180) mueve el servo.
   Responde enseguida: el timer genera los pulsos solo, nada en app_loop() espera al motor. */
static void cmd_servo(const cmd_t *cmd, char *reply, size_t size)
{
    uint32_t deg;

    if (cmd->argc == 0U) {
        servo_status(reply, size);
    } else if (cmd->argc != 1U) {
        (void)snprintf(reply, size, "usage: servo [0..180]");
    } else if (!parse_u32(cmd->argv[0], 0U, SERVO_MAX_DEG, &deg)) {
        (void)snprintf(reply, size, "error: servo accepts 0 to %u degrees", SERVO_MAX_DEG);
    } else {
        (void)servo_set_angle(deg);
        servo_status(reply, size);
    }
}

/* "servo_us <us>": escribe el ancho del pulso (SERVO_MIN_US..SERVO_MAX_US) directamente en CCR3. */
static void cmd_servo_us(const cmd_t *cmd, char *reply, size_t size)
{
    uint32_t us;

    if (cmd->argc != 1U) {
        (void)snprintf(reply, size, "usage: servo_us <%u..%u>", SERVO_MIN_US, SERVO_MAX_US);
    } else if (!parse_u32(cmd->argv[0], SERVO_MIN_US, SERVO_MAX_US, &us)) {
        (void)snprintf(reply, size, "error: servo_us accepts %u to %u us", SERVO_MIN_US, SERVO_MAX_US);
    } else {
        (void)servo_set_pulse_us(us);
        servo_status(reply, size);
    }
}

/* "servo_sweep <deg/s>": barrido continuo entre 0 y 180 grados (1..360 grados/s); 0 lo detiene
   y el servo se queda donde iba. Cualquier "servo" o "servo_us" también lo detiene. */
static void cmd_servo_sweep(const cmd_t *cmd, char *reply, size_t size)
{
    uint32_t speed;

    if (cmd->argc != 1U) {
        (void)snprintf(reply, size, "usage: servo_sweep <0..%u deg/s>  (0 = stop)", SERVO_MAX_SPEED);
    } else if (!parse_u32(cmd->argv[0], 0U, SERVO_MAX_SPEED, &speed)) {
        (void)snprintf(reply, size, "error: servo_sweep accepts 0 to %u deg/s", SERVO_MAX_SPEED);
    } else {
        (void)servo_sweep(speed);
        servo_status(reply, size);
    }
}

/* Una línea con todo lo que se puede verificar con el osciloscopio:
   "servo: 90 deg, pulse 1500 us (duty 7.50 %), 50 Hz on PB8 TIM4_CH3, sweep off"
   duty = pulso / 20000 us x 100 = pulso / 200 (en %); los centésimos son (pulso % 200) / 2. */
static void servo_status(char *reply, size_t size)
{
    uint32_t us = servo_get_pulse_us();
    char sweep[24];

    if (!servo_is_on()) {
        (void)snprintf(reply, size, "servo: off (no pulses, PB8 low), last angle %lu deg",
                       (unsigned long)servo_get_angle());
        return;
    }
    if (servo_get_sweep_speed() > 0U) {
        (void)snprintf(sweep, sizeof sweep, "sweep %lu deg/s", (unsigned long)servo_get_sweep_speed());
    } else {
        (void)snprintf(sweep, sizeof sweep, "sweep off");
    }
    (void)snprintf(reply, size, "servo: %lu deg, pulse %lu us (duty %lu.%02lu %%), 50 Hz on PB8 TIM4_CH3, %s",
                   (unsigned long)servo_get_angle(), (unsigned long)us,
                   (unsigned long)(us / 200U), (unsigned long)((us % 200U) / 2U), sweep);
}

/* Convierte 'text' (entero decimal sin signo) y verifica que esté entre min y max. */
static bool parse_u32(const char *text, uint32_t min, uint32_t max, uint32_t *out)
{
    char *end = NULL;
    unsigned long value;

    if ((text[0] < '0') || (text[0] > '9')) {   /* strtoul aceptaría "-5" o " 5": se exige un dígito */
        return false;
    }
    value = strtoul(text, &end, 10);
    if ((*end != '\0') || (value < min) || (value > max)) {
        return false;
    }
    *out = (uint32_t)value;
    return true;
}

/* Escribe 'hz' en la unidad más cómoda (MHz, kHz o Hz) usando solo enteros.
   Si la división es exacta no muestra decimales ("20 MHz"); si no, muestra 2 ("33.33 MHz").
   Los decimales se truncan (no se redondean): 32768 Hz -> "32.76 kHz". */
static void format_freq(uint32_t hz, char *out, size_t size)
{
    uint32_t unit;      // cuántos Hz vale la unidad elegida: 1000000 (MHz) o 1000 (kHz)
    const char *name;   // texto de la unidad

    if (hz >= 1000000U) {          // 1 MHz o más
        unit = 1000000U;
        name = "MHz";
    } else if (hz >= 1000U) {      // entre 1 kHz y 1 MHz
        unit = 1000U;
        name = "kHz";
    } else {                       // menos de 1 kHz: se escribe en Hz, sin decimales
        (void)snprintf(out, size, "%lu Hz", (unsigned long)hz);
        return;
    }

    uint32_t whole = hz / unit;                   // parte entera:  33333333 / 1000000 = 33
    uint32_t cents = (hz % unit) / (unit / 100U); // centésimas:    333333 / 10000      = 33

    if ((hz % unit) == 0U) {       // división exacta: sin decimales -> "20 MHz"
        (void)snprintf(out, size, "%lu %s", (unsigned long)whole, name);
    } else {                       // %02lu rellena con un 0 a la izquierda: 5 -> "05"
        (void)snprintf(out, size, "%lu.%02lu %s", (unsigned long)whole, (unsigned long)cents, name);
    }
}

/* "mco": escribe la fuente, el prescaler y la frecuencia esperada en PA8. */
static void cmd_mco_status(char *reply, size_t size)
{
    char freq[16];                                       // ej. "33.33 MHz"

    format_freq(mco_get_freq_hz(), freq, sizeof freq);   // convierte los Hz a texto con unidad
    (void)snprintf(reply, size, "mco1 (PA8): source %s, div %lu, %s",
                   mco_source_name(mco_get_source()),
                   (unsigned long)mco_get_div(), freq);
}

/* "mco_source <hsi|lse|pll>": convierte el texto en una fuente y la aplica. */
static void cmd_mco_source(const cmd_t *cmd, char *reply, size_t size)
{
    mco_src_t src;

    if (cmd->argc != 1U) { // exige exactamente 1 argumento
        (void)snprintf(reply, size, "usage: mco_source <hsi|lse|pll>");
    } else if (!mco_parse_source(cmd->argv[0], &src)) { // la palabra no es una fuente conocida
        (void)snprintf(reply, size, "error: '%s' is not hsi, lse or pll", cmd->argv[0]);
    } else if (!mco_set_source(src)) { // el oscilador de esa fuente no arrancó en mco_init()
        (void)snprintf(reply, size, "error: %s oscillator is not running", cmd->argv[0]);
    } else { // cambio aplicado: responde con el estado nuevo
        cmd_mco_status(reply, size);
    }
}

/* "mco_div <1..5>": verifica que el argumento sea un entero de 1 a 5 y cambia el prescaler. */
static void cmd_mco_div(const cmd_t *cmd, char *reply, size_t size)
{
    char *end = NULL; // apuntará al carácter donde se detuvo strtol
    long div;         // divisor convertido

    if (cmd->argc != 1U) { // exige exactamente 1 argumento
        (void)snprintf(reply, size, "usage: mco_div <1..5>");
        return;
    }
    div = strtol(cmd->argv[0], &end, 10); // texto -> número en base 10
    if ((end == cmd->argv[0]) || (*end != '\0')) { // no era un número completo
        (void)snprintf(reply, size, "error: '%s' is not a number", cmd->argv[0]);
    } else if ((div < 0L) || !mco_set_div((uint32_t)div)) { // fuera del rango 1..5
        (void)snprintf(reply, size, "error: mco_div accepts %u to %u", MCO_DIV_MIN, MCO_DIV_MAX);
    } else { // cambio aplicado: responde con el estado nuevo
        cmd_mco_status(reply, size);
    }
}

#if APP_USE_MPU6050
/* ---- Comandos del acelerómetro MPU-6050 (etapa 1: lectura simple) ------- */

/* "i2c_scan [1|2]": recorre 0x08..0x77 del bus elegido (1 por defecto) y escribe las direcciones
   que respondieron con ACK. I2C1: debe aparecer 0x68 (GY-521 con AD0 a GND).
   I2C2: deben aparecer 0x3C (OLED), 0x50 (EEPROM del Tiny RTC) y 0x68 (DS1307). */
static void cmd_i2c_scan(const cmd_t *cmd, char *reply, size_t size)
{
    uint8_t found[8];                                    // guarda hasta 8 direcciones encontradas
    uint8_t count;                                       // total de direcciones que respondieron
    unsigned bus = 1U;                                   // bus a recorrer
    size_t used;

    if ((cmd->argc == 1U) && (strcmp(cmd->argv[0], "2") == 0)) {
        bus = 2U;
    } else if ((cmd->argc > 1U) || ((cmd->argc == 1U) && (strcmp(cmd->argv[0], "1") != 0))) {
        (void)snprintf(reply, size, "usage: i2c_scan [1|2]");
        return;
    }
#if APP_USE_RTC
    count = (bus == 2U) ? i2c2_ScanBus(found, sizeof found) : i2c1_ScanBus(found, sizeof found);
#else
    if (bus == 2U) {
        (void)snprintf(reply, size, "error: i2c2 is part of rtc, disabled in app_config.h");
        return;
    }
    count = i2c1_ScanBus(found, sizeof found);
#endif
    if (count == 0U) {
        (void)snprintf(reply, size, "i2c%u: no device found (check SDA, SCL, VCC and GND)", bus);
        return;
    }
    used = (size_t)snprintf(reply, size, "i2c%u: %u device(s):", bus, (unsigned)count);
    for (uint8_t i = 0U; (i < count) && (i < sizeof found) && (used < size); i++) {
        used += (size_t)snprintf(&reply[used], size - used, " 0x%02X", found[i]);
    }
}

/* "mpu_init": repite la secuencia de arranque (útil si se conectó el sensor con la tarjeta encendida). */
static void cmd_mpu_init(char *reply, size_t size)
{
    if (!mpu6050_init()) {
        (void)snprintf(reply, size, "error: mpu6050 does not answer at 0x%02X", MPU6050_ADDR_7BIT);
    } else {
        (void)snprintf(reply, size, "ok: mpu6050 awake, +-2 g (WHO_AM_I 0x%02X)", mpu6050_get_who_am_i());
    }
}

/* "mpu_id": lee WHO_AM_I (0x75). Debe dar 0x68 aunque el sensor esté dormido. */
static void cmd_mpu_id(char *reply, size_t size)
{
    uint8_t id;

    if (!mpu6050_read_reg(MPU6050_REG_WHO_AM_I, &id)) {
        (void)snprintf(reply, size, "error: no answer from 0x%02X", MPU6050_ADDR_7BIT);
    } else if (id != MPU6050_WHO_AM_I_VALUE) {
        (void)snprintf(reply, size, "WHO_AM_I 0x%02X (expected 0x%02X: clone or other chip?)",
                       id, MPU6050_WHO_AM_I_VALUE);
    } else {
        (void)snprintf(reply, size, "WHO_AM_I 0x%02X ok", id);
    }
}

/* "accel": muestra X, Y, Z en cuentas crudas (int16_t) y en g.
   Normalmente es la última muestra del muestreo a 1 kHz (no toca el bus). Si no están llegando
   muestras (INT desconectado o sensor dormido) hace una lectura directa y lo avisa al final.
   En reposo y plano, Z debería marcar cerca de +1.000 g (la gravedad) y X, Y cerca de 0. */
static void cmd_accel(char *reply, size_t size)
{
    mpu6050_accel_t a;
    char gx[12];
    char gy[12];
    char gz[12];
    const char *note = "";                     // aviso extra al final de la línea

    if (!mpu6050_is_ready()) {                 // sin init el sensor sigue dormido: datos congelados
        (void)snprintf(reply, size, "error: mpu6050 not initialized (type mpu_init)");
        return;
    }
    if (!mpu6050_get_latest(&a)) {             // no llegan muestras por INT: lectura directa
        if (!mpu6050_read_accel(&a)) {
            (void)snprintf(reply, size, "error: read failed (no ACK)");
            return;
        }
        note = " (direct read: no INT samples, check INT on PB0/A3 or mpu_rate)";
    }
    format_mg(mpu6050_raw_to_mg(a.x), gx, sizeof gx);
    format_mg(mpu6050_raw_to_mg(a.y), gy, sizeof gy);
    format_mg(mpu6050_raw_to_mg(a.z), gz, sizeof gz);
    (void)snprintf(reply, size, "raw x=%d y=%d z=%d | g x=%s y=%s z=%s%s",
                   (int)a.x, (int)a.y, (int)a.z, gx, gy, gz, note);
}

/* "mpu_rate": muestras en el último segundo (debe ser ~1000), perdidas y errores desde el arranque.
   Si dice 0: revisar el cable INT -> PB0 (A3), o el sensor está dormido (mpu_init). */
static void cmd_mpu_rate(char *reply, size_t size)
{
    mpu6050_stats_t st;

    mpu6050_get_stats(&st);
    (void)snprintf(reply, size, "mpu6050: %lu samples/s (target %u), total %lu, lost %lu, noise %lu, i2c errors %lu, bus resets %lu",
                   (unsigned long)st.rate_hz, MPU6050_SAMPLE_RATE_HZ, (unsigned long)st.total,
                   (unsigned long)st.lost, (unsigned long)st.noise, (unsigned long)st.i2c_errors,
                   (unsigned long)st.recoveries);
}

/* "capture": las próximas 512 muestras se guardan en los arreglos (tarda 512 ms).
   El muestreo y la "última muestra" siguen funcionando igual durante la captura. */
static void cmd_capture(char *reply, size_t size)
{
    if (!mpu6050_capture_start()) {
        (void)snprintf(reply, size, "error: no samples arriving (check mpu_rate)");
    } else {
        (void)snprintf(reply, size, "capturing %u samples at %u Hz (%u ms), then type send",
                       MPU6050_CAPTURE_LEN, MPU6050_SAMPLE_RATE_HZ,
                       (unsigned)((MPU6050_CAPTURE_LEN * 1000U) / MPU6050_SAMPLE_RATE_HZ));
    }
}

/* "send": imprime la captura completa en CSV. Aquí solo se responde cuántas muestras van;
   el encabezado y las 512 líneas los entrega commands_poll() una por una (no caben en una sola respuesta). */
static void cmd_send(char *reply, size_t size)
{
    if (mpu6050_capture_busy()) {
        (void)snprintf(reply, size, "error: capture in progress (%u/%u), try again",
                       (unsigned)mpu6050_capture_count(), MPU6050_CAPTURE_LEN);
        return;
    }
    send_total = mpu6050_capture_count();
    if (send_total == 0U) {
        (void)snprintf(reply, size, "error: nothing captured yet (type capture)");
        return;
    }
    send_index  = 0U;
    send_header = true;
    send_active = true;
    (void)snprintf(reply, size, "sending %u samples at %u Hz, CSV in g:", (unsigned)send_total,
                   MPU6050_SAMPLE_RATE_HZ);
}

/* Una línea de "send" por llamada: "x,y,z" en g con 3 decimales. *finished = true en la última. */
static bool send_poll(char *reply, size_t size, bool *finished)
{
    mpu6050_accel_t a;
    char gx[12];
    char gy[12];
    char gz[12];

    if (!send_active) {
        return false;
    }
    if (send_header) {                               /* primera línea: nombres de las columnas */
        send_header = false;
        (void)snprintf(reply, size, "x_g,y_g,z_g");
        return true;
    }
    if (!mpu6050_capture_get(send_index, &a)) {     /* no debería pasar: la captura cambió */
        send_active = false;
        *finished = true;
        (void)snprintf(reply, size, "error: capture changed while sending");
        return true;
    }
    /* Los arreglos guardan cuentas crudas (int16_t); la conversión a g se hace aquí, al imprimir */
    format_mg(mpu6050_raw_to_mg(a.x), gx, sizeof gx);
    format_mg(mpu6050_raw_to_mg(a.y), gy, sizeof gy);
    format_mg(mpu6050_raw_to_mg(a.z), gz, sizeof gz);
    (void)snprintf(reply, size, "%s,%s,%s", gx, gy, gz);   /* sin índice: al graficar, i sería una recta que tapa las demás trazas */
    send_index++;
    if (send_index >= send_total) {
        send_active = false;
        *finished = true;
    }
    return true;
}

/* Escribe mili-g como g con 3 decimales usando solo enteros: -1234 mg -> "-1.234".
   El signo se maneja aparte para que -0.5 g no salga como "0.-500". */
static void format_mg(int32_t mg, char *out, size_t size)
{
    char sign = (mg < 0) ? '-' : '+';
    uint32_t abs_mg = (mg < 0) ? (uint32_t)(-mg) : (uint32_t)mg;

    (void)snprintf(out, size, "%c%lu.%03lu", sign,
                   (unsigned long)(abs_mg / 1000U), (unsigned long)(abs_mg % 1000U));
}
#endif /* APP_USE_MPU6050 */

#if APP_USE_RTC
/* ---- Comandos del reloj DS1307 (punto 4) ---------------------------------- */

static const char *const day_names[8] = { "???", "mon", "tue", "wed", "thu", "fri", "sat", "sun" };

/* Convierte texto decimal a número y verifica min..max. false si no es número o está fuera de rango. */
static bool parse_dec(const char *text, uint32_t min, uint32_t max, uint8_t *out)
{
    char *end = NULL;
    unsigned long value = strtoul(text, &end, 10);

    if ((end == text) || (*end != '\0') || (value < min) || (value > max)) {
        return false;
    }
    *out = (uint8_t)value;
    return true;
}

/* "rtc_set_time <hh> <mm> <ss>": valida, escribe 0x00..0x02 (CH = 0, 24 h) y lee de vuelta. */
static void cmd_rtc_set_time(const cmd_t *cmd, char *reply, size_t size)
{
    uint8_t h;
    uint8_t m;
    uint8_t s;
    ds1307_time_t t;

    if (cmd->argc != 3U) {
        (void)snprintf(reply, size, "usage: rtc_set_time <hh> <mm> <ss>   (24 h, e.g. rtc_set_time 14 30 00)");
        return;
    }
    if (!parse_dec(cmd->argv[0], 0U, 23U, &h) || !parse_dec(cmd->argv[1], 0U, 59U, &m) ||
        !parse_dec(cmd->argv[2], 0U, 59U, &s)) {
        (void)snprintf(reply, size, "error: hh 0..23, mm 0..59, ss 0..59");
        return;
    }
    if (!ds1307_set_time(h, m, s) || !ds1307_read(&t)) {     // escribe y lee de vuelta para confirmar
        (void)snprintf(reply, size, "error: rtc does not answer at 0x%02X on i2c2", DS1307_ADDR_7BIT);
        return;
    }
    (void)snprintf(reply, size, "ok: time %02u:%02u:%02u (%s)", t.hours, t.minutes, t.seconds,
                   t.running ? "running" : "stopped");
}

/* "rtc_set_date <dd> <mm> <yy> <dow>": valida (incluye días por mes y año bisiesto) y escribe 0x03..0x06. */
static void cmd_rtc_set_date(const cmd_t *cmd, char *reply, size_t size)
{
    static const uint8_t days_in_month[13] = { 0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    uint8_t d;
    uint8_t mo;
    uint8_t y;
    uint8_t dow;
    uint8_t max_day;
    ds1307_time_t t;

    if (cmd->argc != 4U) {
        (void)snprintf(reply, size, "usage: rtc_set_date <dd> <mm> <yy> <dow 1=mon..7=sun>   (e.g. rtc_set_date 05 12 26 6)");
        return;
    }
    if (!parse_dec(cmd->argv[1], 1U, 12U, &mo) || !parse_dec(cmd->argv[2], 0U, 99U, &y) ||
        !parse_dec(cmd->argv[3], 1U, 7U, &dow)) {
        (void)snprintf(reply, size, "error: mm 1..12, yy 0..99, dow 1..7");
        return;
    }
    max_day = days_in_month[mo];
    if ((mo == 2U) && ((y % 4U) == 0U)) {   /* 2000..2099: bisiesto si yy es múltiplo de 4 */
        max_day = 29U;
    }
    if (!parse_dec(cmd->argv[0], 1U, max_day, &d)) {
        (void)snprintf(reply, size, "error: day must be 1..%u for month %u", max_day, mo);
        return;
    }
    if (!ds1307_set_date(d, mo, y, dow) || !ds1307_read(&t)) {
        (void)snprintf(reply, size, "error: rtc does not answer at 0x%02X on i2c2", DS1307_ADDR_7BIT);
        return;
    }
    (void)snprintf(reply, size, "ok: date 20%02u-%02u-%02u %s", t.year, t.month, t.date,
                   day_names[(t.day_of_week <= 7U) ? t.day_of_week : 0U]);
}

/* "rtc_get": fecha, hora y estado. Escribirlo varias veces muestra que los segundos avanzan
   (o que no avanzan si CH = 1: oscilador detenido). */
static void cmd_rtc_get(char *reply, size_t size)
{
    ds1307_time_t t;

    if (!ds1307_read(&t)) {
        (void)snprintf(reply, size, "error: rtc does not answer at 0x%02X on i2c2", DS1307_ADDR_7BIT);
        return;
    }
    format_rtc(&t, reply, size);
}

/* Escribe "2026-12-31 23:59:55 thu (running)". La usan rtc_get y la vigilancia de rtc_newyear. */
static void format_rtc(const ds1307_time_t *t, char *out, size_t size)
{
    (void)snprintf(out, size, "20%02u-%02u-%02u %02u:%02u:%02u %s (%s)",
                   t->year, t->month, t->date, t->hours, t->minutes, t->seconds,
                   day_names[(t->day_of_week <= 7U) ? t->day_of_week : 0U],
                   t->running ? "running" : "stopped: CH = 1, use rtc_set_time");
}

/* "rtc_newyear": con una sola instrucción prueba el calendario del DS1307.
   Pone jueves 31/12/2026 23:59:55 y activa la vigilancia: commands_poll() imprime cada segundo nuevo
   y, tras 10 s, compara lo que contó el RTC contra HAL_GetTick() y revisa que llegó a viernes 01/01/2027.
   Ojo: borra la hora real; después hay que volver a ponerla con rtc_set_date y rtc_set_time. */
static void cmd_rtc_newyear(char *reply, size_t size)
{
    ds1307_time_t t;

    /* primero la fecha y luego la hora: la hora es la que arranca el reloj (CH = 0) */
    if (!ds1307_set_date(31U, 12U, 26U, 4U) || !ds1307_set_time(23U, 59U, 55U) || !ds1307_read(&t)) {
        (void)snprintf(reply, size, "error: rtc does not answer at 0x%02X on i2c2", DS1307_ADDR_7BIT);
        return;
    }
    watch_last_sec  = t.seconds;
    watch_edges     = 0U;
    watch_last_poll = HAL_GetTick();
    watch_active    = true;
    (void)snprintf(reply, size, "ok: set 2026-12-31 23:59:55 thu, watching 10 s (any command stops it)");
}
#endif /* APP_USE_RTC */

#if APP_USE_OLED
/* ---- Comando del OLED (punto 8) ------------------------------------------------ */

/* "oled": estado (pantalla actual, imágenes por segundo, errores).
   "oled accel" u "oled 1": pantalla del acelerómetro. "oled rtc" u "oled 2": reloj y servo.
   Solo cambia una variable: la pantalla nueva aparece en el siguiente cuadro (~100 ms). */
static void cmd_oled(const cmd_t *cmd, char *reply, size_t size)
{
    display_screen_t s;

    if (cmd->argc > 1U) {
        (void)snprintf(reply, size, "usage: oled [accel|rtc]   (or oled 1 / oled 2)");
        return;
    }
    if (cmd->argc == 1U) {
        if (!display_parse_screen(cmd->argv[0], &s)) {
            (void)snprintf(reply, size, "error: '%s' is not accel (1) or rtc (2)", cmd->argv[0]);
            return;
        }
        display_set_screen(s);
    }
    if (!oled_is_present()) {
        (void)snprintf(reply, size, "oled: screen %s, but no answer at 0x%02X on i2c2 (retrying every 2 s)",
                       display_screen_name(display_get_screen()), OLED_ADDR_7BIT);
        return;
    }
    (void)snprintf(reply, size, "oled: screen %s, %lu fps, frames %lu, errors %lu, i2c2 bus resets %lu",
                   display_screen_name(display_get_screen()), (unsigned long)display_fps(),
                   (unsigned long)oled_frame_count(), (unsigned long)oled_error_count(),
                   (unsigned long)i2c2_recovery_count());
}
#endif /* APP_USE_OLED */

/* Se llama en cada vuelta de app_loop(). Sin trabajo pendiente devuelve false enseguida. */
bool commands_poll(char *reply, size_t size, bool *finished)
{
    *finished = false;
#if APP_USE_MPU6050
    if (send_poll(reply, size, finished)) {  /* "send" en curso: entrega la siguiente línea */
        return true;
    }
#endif
#if APP_USE_RTC
    ds1307_time_t t;
    uint32_t now = HAL_GetTick();
    size_t used;

    if ((!watch_active) || ((now - watch_last_poll) < RTC_WATCH_POLL_MS)) {
        return false;                       /* nada que vigilar, o todavía no toca leer */
    }
    watch_last_poll = now;
    if (!ds1307_read(&t)) {
        watch_active = false;
        *finished = true;
        (void)snprintf(reply, size, "error: rtc stopped answering");
        return true;
    }
    if (t.seconds == watch_last_sec) {
        return false;                       /* el segundo no ha cambiado: nada que imprimir */
    }
    watch_last_sec = t.seconds;
    if (watch_edges == 0U) {
        watch_first_tick = now;             /* se mide desde el primer cambio: el primer segundo,
                                               que pudo quedar incompleto al escribir la hora, no cuenta */
    }
    watch_edges++;
    format_rtc(&t, reply, size);
    if (watch_edges >= RTC_WATCH_EDGES) {   /* último: compara contra el SysTick y revisa el calendario */
        bool calendar_ok = (t.year == 27U) && (t.month == 1U) && (t.date == 1U) &&
                           (t.hours == 0U) && (t.minutes == 0U) && (t.day_of_week == 5U);
        used = strlen(reply);
        (void)snprintf(&reply[used], size - used, "\r\ndone: rtc %u s, tick %lu ms, new year %s",
                       (unsigned)(RTC_WATCH_EDGES - 1U), (unsigned long)(now - watch_first_tick),
                       calendar_ok ? "ok" : "FAILED");
        watch_active = false;
        *finished = true;
    }
    return true;
#else
    (void)reply;
    (void)size;
    return false;
#endif
}

/* Core/common/commands.c — Qué hace cada comando; no hay código de UART en este archivo */
#include <stdio.h>
#include "stm32f4xx_hal.h"
#include "commands.h"
#include "heartbeat.h"
#include "app_config.h"     /* APP_USE_MPU6050 / APP_USE_OLED: enciende o apaga grupos de comandos */
#include <string.h>
#include "game.h"           /* start, pause y game: eventos y estado del Breakout (Core/app_breakout) */
#if APP_USE_MPU6050
#include "mpu6050.h"
#endif
#if APP_USE_OLED
#include "i2c2.h"
#include "oled.h"
#include "display.h"
#endif

/* Prototipos de funciones que ejecutan los comandos con argumentos */
#if APP_USE_MPU6050
static void cmd_i2c_scan(const cmd_t *cmd, char *reply, size_t size);
static void cmd_mpu_init(char *reply, size_t size);
static void cmd_mpu_id(char *reply, size_t size);
static void cmd_accel(char *reply, size_t size);
static void format_mg(int32_t mg, char *out, size_t size);
static void cmd_mpu_rate(char *reply, size_t size);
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
    switch (cmd->id) {
    case CMD_HELP: // muestra los comandos disponibles
        (void)snprintf(reply, size,
                       "general: help, info\r\n"
                       "mpu6050: i2c_scan [1|2], mpu_init, mpu_id, accel, mpu_rate\r\n"
                       "oled:    oled [game|accel]\r\n"
                       "game:    start, pause, game");   /* ~140 caracteres: cabe de sobra en reply[400] de app.c */
        break;
    case CMD_INFO: // reporta el periodo actual del LED heartbeat
        (void)snprintf(reply, size, "blink %lu ms", (unsigned long)heartbeat_get_period());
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
#else
    case CMD_I2C_SCAN: // con APP_USE_MPU6050 = 0 los comandos existen pero avisan que el módulo está apagado
    case CMD_MPU_INIT:
    case CMD_MPU_ID:
    case CMD_ACCEL:
    case CMD_MPU_RATE:
        (void)snprintf(reply, size, "error: mpu6050 disabled in app_config.h");
        break;
#endif
#if APP_USE_OLED
    case CMD_OLED: // estado del OLED: imágenes por segundo, errores y reinicios del bus
        cmd_oled(cmd, reply, size);
        break;
#else
    case CMD_OLED:
        (void)snprintf(reply, size, "error: oled disabled in app_config.h");
        break;
#endif
    case CMD_START: // evento externo: solo levanta la bandera; la máquina de estados decide qué hacer
        game_request_start();
        (void)snprintf(reply, size, "ok: start (state was %s)", game_state_name(game_get()->state));
        break;
    case CMD_PAUSE:
        game_request_pause();
        (void)snprintf(reply, size, "ok: pause (state was %s)", game_state_name(game_get()->state));
        break;
    case CMD_GAME: { // foto del juego en texto
        const game_view_t *v = game_get();
        (void)snprintf(reply, size, "game: %s, level %u, lives %u, score %u, bricks left %u, paddle x %d",
                       game_state_name(v->state), (unsigned)v->level, (unsigned)v->lives,
                       (unsigned)v->score, (unsigned)v->bricks_left, (int)v->paddle_x);
        break;
    }
    case CMD_UNKNOWN: // comando no encontrado en la tabla
    default:
        (void)snprintf(reply, size, "error: unknown command '%s' (type help)", cmd->name);
        break;
    }
}

#if APP_USE_MPU6050
/* ---- Comandos del acelerómetro MPU-6050 (etapa 1: lectura simple) ------- */

/* "i2c_scan [1|2]": recorre 0x08..0x77 del bus elegido (1 por defecto) y escribe las direcciones
   que respondieron con ACK. I2C1: debe aparecer 0x68 (GY-521 con AD0 a GND).
   I2C2: debe aparecer 0x3C (OLED). */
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
#if APP_USE_OLED
    count = (bus == 2U) ? i2c2_ScanBus(found, sizeof found) : i2c1_ScanBus(found, sizeof found);
#else
    if (bus == 2U) {
        (void)snprintf(reply, size, "error: i2c2 is part of oled, disabled in app_config.h");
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

#if APP_USE_OLED
/* ---- Comando del OLED ------------------------------------------------ */

/* "oled": estado del OLED (imágenes por segundo, imágenes enviadas, errores y reinicios del bus I2C2).
   "oled game" / "oled accel": cambia la pantalla (el juego o la bolita del acelerómetro). */
static void cmd_oled(const cmd_t *cmd, char *reply, size_t size)
{
    if ((cmd->argc == 1U) && (strcmp(cmd->argv[0], "game") == 0)) {
        display_set_screen(SCREEN_GAME);
        (void)snprintf(reply, size, "oled: screen game");
        return;
    }
    if ((cmd->argc == 1U) && (strcmp(cmd->argv[0], "accel") == 0)) {
        display_set_screen(SCREEN_ACCEL);
        (void)snprintf(reply, size, "oled: screen accel");
        return;
    }
    if (cmd->argc > 0U) {
        (void)snprintf(reply, size, "usage: oled [game|accel]");
        return;
    }
    if (!oled_is_present()) {
        (void)snprintf(reply, size, "oled: no answer at 0x%02X on i2c2 (retrying every 2 s)", OLED_ADDR_7BIT);
        return;
    }
    (void)snprintf(reply, size, "oled: %lu fps, frames %lu, errors %lu, i2c2 bus resets %lu",
                   (unsigned long)display_fps(), (unsigned long)oled_frame_count(),
                   (unsigned long)oled_error_count(), (unsigned long)i2c2_recovery_count());
}
#endif /* APP_USE_OLED */

/* Se llama en cada vuelta de app_loop(). Sirve para comandos que siguen escribiendo líneas después
   de responder (en el examen eran "send" y "rtc_newyear"). Por ahora ninguno lo hace: devuelve false.
   Se deja porque los reportes periódicos del juego (score, lives) podrán salir por aquí. */
bool commands_poll(char *reply, size_t size, bool *finished)
{
    (void)reply;            /* sin uso por ahora: (void) evita la advertencia "unused parameter" */
    (void)size;
    *finished = false;
    return false;
}

/* Core/common/commands.c — Qué hace cada comando; no hay código de UART en este archivo */
#include <stdio.h>
#include <stdlib.h>
#include "stm32f4xx_hal.h"
#include "commands.h"
#include "heartbeat.h"
#include "pwm.h"
#include "mco.h"

/* Prototipos de funciones que ejecutan los comandos con argumentos */
static void cmd_blink(const cmd_t *cmd, char *reply, size_t size);
static void cmd_echo(const cmd_t *cmd, char *reply, size_t size);
static void cmd_pwm(const cmd_t *cmd, char *reply, size_t size);
static void cmd_mco_status(char *reply, size_t size);
static void format_freq(uint32_t hz, char *out, size_t size);
static void cmd_mco_source(const cmd_t *cmd, char *reply, size_t size);
static void cmd_mco_div(const cmd_t *cmd, char *reply, size_t size);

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
                       "commands: help, info, blink <ms>, echo <text>, pwm <0..100>, "
                       "mco, mco_source <hsi|lse|pll>, mco_div <1..5>");
        break;
    case CMD_INFO: // reporta tiempo encendido (HAL_GetTick) y periodo actual del LED heartbeat
        (void)snprintf(reply, size, "uptime %lu ms, blink %lu ms",
                       (unsigned long)HAL_GetTick(), (unsigned long)heartbeat_get_period());
        break;
    case CMD_BLINK: //lógica del comando blink
        cmd_blink(cmd, reply, size);
        break;
    case CMD_ECHO: //lógica del comando echo
        cmd_echo(cmd, reply, size);
        break;
    case CMD_PWM: //lógica del comando pwm
        cmd_pwm(cmd, reply, size);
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
    case CMD_UNKNOWN: // comando no encontrado en la tabla
    default:
        (void)snprintf(reply, size, "error: unknown command '%s' (type help)", cmd->name);
        break;
    }
}

/* "blink <ms>": verifica que el argumento sea un número entero en el rango permitido
   y luego cambia el periodo del LED heartbeat. */
static void cmd_blink(const cmd_t *cmd, char *reply, size_t size)
{
    char *end = NULL; // apuntará al primer carácter que no sea dígito tras convertir el texto
    long period_ms;   //almacena el número convertido

    if (cmd->argc != 1U) { // exige exactamente 1 argumento
        (void)snprintf(reply, size, "usage: blink <ms>");
        return;
    }
    period_ms = strtol(cmd->argv[0], &end, 10); // convierte el texto a entero largo en base 10
    if ((end == cmd->argv[0]) || (*end != '\0')) { // falló si no leyó ningún dígito o sobró basura al final
        (void)snprintf(reply, size, "error: '%s' is not a number", cmd->argv[0]);
    } else if ((period_ms < 0L) || !heartbeat_set_period((uint32_t)period_ms)) { // valida que no sea negativo y esté dentro del rango
        (void)snprintf(reply, size, "error: blink accepts %u to %u ms",
                       HEARTBEAT_MIN_MS, HEARTBEAT_MAX_MS);
    } else { // cambio aplicado con éxito
        (void)snprintf(reply, size, "ok: blink %ld ms", period_ms);
    }
}

/* "echo <text>": copia los argumentos de vuelta en reply, separados por un espacio.
   Se detiene antes si el arreglo reply se llena; el texto siempre termina en '\0'. */
static void cmd_echo(const cmd_t *cmd, char *reply, size_t size)
{
    size_t used = 0U;    /* cantidad de caracteres ya escritos en reply */

    reply[0] = '\0';    /* si no hay argumentos, devuelve una respuesta vacía */
    for (uint8_t i = 0U; i < cmd->argc; i++) {
        /* en la primera posición libre escribe un espacio (excepto antes de la palabra 0) y luego la palabra */
        int written = snprintf(&reply[used], size - used, "%s%s",
                               (i == 0U) ? "" : " ", cmd->argv[i]);
        /* snprintf devuelve cuántos caracteres habría escrito, sin contar el '\0'.
           Negativo = error; mayor o igual que el espacio restante = se recortó: se detiene aquí */
        if ((written < 0) || ((size_t)written >= (size - used))) {
            break;
        }
        used += (size_t)written;    /* la siguiente palabra irá justo después de esta */
    }
}

/* "pwm <percent>": verifica que el argumento sea un entero de 0 a 100
   y luego cambia el ciclo de trabajo (duty cycle) de la salida PWM. */
static void cmd_pwm(const cmd_t *cmd, char *reply, size_t size)
{
    char *end = NULL; // apuntará al carácter donde se detuvo strtol
    long percent;     // porcentaje convertido

    if (cmd->argc != 1U) { // exige exactamente 1 argumento
        (void)snprintf(reply, size, "usage: pwm <0..100>");
        return;
    }
    percent = strtol(cmd->argv[0], &end, 10); // convierte el argumento a número entero en base 10
    if ((end == cmd->argv[0]) || (*end != '\0')) { // verifica que toda la cadena sea un número válido
        (void)snprintf(reply, size, "error: '%s' is not a number", cmd->argv[0]);
    } else if ((percent < 0L) || (percent > 100L)) { // verifica el rango permitido 0..100
        (void)snprintf(reply, size, "error: pwm accepts 0 to 100 %%");
    } else if (!pwm_set_duty((uint32_t)percent)) { // intenta aplicar el duty; falla si pwm_init() no fue llamado en esta etapa
        (void)snprintf(reply, size, "error: pwm is not started in this application");
    } else { // cambio de PWM aplicado correctamente
        (void)snprintf(reply, size, "ok: pwm %ld %%", percent);
    }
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

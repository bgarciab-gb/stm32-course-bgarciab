/* Core/common/cmd_parser.h — Divide una línea de texto en un comando y sus argumentos */
#ifndef CMD_PARSER_H 
#define CMD_PARSER_H

#include <stdbool.h>
#include <stdint.h>

#define CMD_MAX_ARGS    4U /* Número máximo de argumentos permitidos después del nombre del comando */

/* Identificadores de los comandos válidos del sistema */
typedef enum {
    CMD_HELP,   /* Comando "help" */
    CMD_INFO,   /* Comando "info" */
    CMD_SERVO,       /* Comando "servo [0..180]": mueve el servo a ese ángulo o muestra su estado */
    CMD_SERVO_US,    /* Comando "servo_us <500..2500>": escribe el ancho del pulso en us */
    CMD_SERVO_SWEEP, /* Comando "servo_sweep <0..360>": barrido 0-180 en grados/s (0 lo detiene) */
    CMD_SERVO_OFF,   /* Comando "servo_off": deja de enviar pulsos, el servo queda suelto */
    CMD_MCO,     /* Comando "mco": muestra fuente, prescaler y frecuencia de MCO1 */
    CMD_MCO_SOURCE,  /* Comando "mco_source <hsi|lse|pll>": cambia la señal de MCO1 */
    CMD_MCO_DIV,  /* Comando "mco_div <1..5>": cambia el prescaler de MCO1 */
    CMD_I2C_SCAN, /* Comando "i2c_scan [1|2]": lista las direcciones que responden en I2C1 o I2C2 */
    CMD_MPU_INIT, /* Comando "mpu_init": reinicia y despierta el MPU-6050 */
    CMD_MPU_ID,   /* Comando "mpu_id": lee el registro WHO_AM_I (0x75) */
    CMD_ACCEL,    /* Comando "accel": muestra la última muestra X, Y, Z del acelerómetro */
    CMD_MPU_RATE, /* Comando "mpu_rate": muestras por segundo, perdidas y errores del muestreo a 1 kHz */
    CMD_CAPTURE,  /* Comando "capture": llena los arreglos de 512 muestras por eje */
    CMD_SEND,     /* Comando "send": imprime la captura en CSV (x,y,z en g) */
    CMD_RTC_SET_TIME, /* Comando "rtc_set_time <hh> <mm> <ss>": pone la hora y arranca el DS1307 */
    CMD_RTC_SET_DATE, /* Comando "rtc_set_date <dd> <mm> <yy> <dow>": pone la fecha */
    CMD_RTC_GET,      /* Comando "rtc_get": lee fecha, hora y estado (CH) del DS1307 */
    CMD_RTC_NEWYEAR,  /* Comando "rtc_newyear": pone 31/12/2026 23:59:55 y muestra en vivo el paso a 2027 */
    CMD_OLED,         /* Comando "oled [accel|rtc]": cambia la pantalla del OLED o muestra su estado */
    CMD_UNKNOWN  /* Cualquier texto que no coincida con la tabla de comandos */
} cmd_id_t;

/* Estructura que almacena el resultado de analizar una línea de comando */
typedef struct {
    cmd_id_t    id;             /* Qué comando es; vale CMD_UNKNOWN si no está en la tabla */
    const char *name;             /* La primera palabra de la línea, tal como fue escrita */
    uint8_t     argc;                   /* Cantidad de argumentos después del nombre del comando */
    const char *argv[CMD_MAX_ARGS];     /* Arreglo de punteros a los argumentos, cada uno terminado en '\0' */
    bool        too_many_args;          /* true si se ingresaron más de CMD_MAX_ARGS argumentos */
} cmd_t;

/* Divide 'line' en el mismo arreglo (in-place): los separadores se reemplazan por '\0'.
   Devuelve false si la línea estaba vacía (solo espacios o saltos de línea). */
bool cmd_parse(char *line, cmd_t *cmd);

#endif
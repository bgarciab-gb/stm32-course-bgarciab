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
    CMD_I2C_SCAN, /* Comando "i2c_scan [1|2]": lista las direcciones que responden en I2C1 o I2C2 */
    CMD_MPU_INIT, /* Comando "mpu_init": reinicia y despierta el MPU-6050 */
    CMD_MPU_ID,   /* Comando "mpu_id": lee el registro WHO_AM_I (0x75) */
    CMD_ACCEL,    /* Comando "accel": muestra la última muestra X, Y, Z del acelerómetro */
    CMD_MPU_RATE, /* Comando "mpu_rate": muestras por segundo, perdidas y errores del muestreo a 1 kHz */
    CMD_OLED,         /* Comando "oled [game|accel]": estado del OLED; con argumento cambia de pantalla */
    CMD_START,    /* Comando "start": lanza la bola / reanuda / empieza una partida nueva */
    CMD_PAUSE,    /* Comando "pause": pausa o reanuda el juego */
    CMD_GAME,     /* Comando "game": estado, nivel, vidas, puntos y ladrillos que quedan */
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
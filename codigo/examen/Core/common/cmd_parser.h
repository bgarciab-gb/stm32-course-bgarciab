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
    CMD_BLINK,  /* Comando "blink <ms>" */
    CMD_ECHO,   /* Comando "echo <texto>" */
    CMD_PWM,   /* Comando "pwm <0..100>" */
    CMD_MCO,     /* Comando "mco": muestra fuente, prescaler y frecuencia de MCO1 */
    CMD_MCO_SOURCE,  /* Comando "mco_source <hsi|lse|pll>": cambia la señal de MCO1 */
    CMD_MCO_DIV,  /* Comando "mco_div <1..5>": cambia el prescaler de MCO1 */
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
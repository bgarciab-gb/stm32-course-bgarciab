/* Core/common/cmd_parser.c — No usa hardware en este archivo: también se puede compilar y probar en PC */
#include <string.h>
#include "cmd_parser.h"

/* nombre-identificador para asociar el texto escrito con un valor del enum cmd_id_t */
typedef struct {
    const char *name; // texto del comando
    cmd_id_t    id;   // identificador numérico asociado
} cmd_entry_t;

/* Tabla de comandos reconocidos por el intérprete */
static const cmd_entry_t cmd_table[] = {
    { "help", CMD_HELP  },
    { "info", CMD_INFO  },
    { "servo",       CMD_SERVO       },
    { "servo_us",    CMD_SERVO_US    },
    { "servo_sweep", CMD_SERVO_SWEEP },
    { "servo_off",   CMD_SERVO_OFF   },
    { "mco",        CMD_MCO        },
    { "mco_source", CMD_MCO_SOURCE },
    { "mco_div",    CMD_MCO_DIV    },
    { "i2c_scan",   CMD_I2C_SCAN   },
    { "mpu_init",   CMD_MPU_INIT   },
    { "mpu_id",     CMD_MPU_ID     },
    { "accel",      CMD_ACCEL      },
    { "mpu_rate",   CMD_MPU_RATE   },
    { "capture",    CMD_CAPTURE    },
    { "send",       CMD_SEND       },
    { "rtc_set_time", CMD_RTC_SET_TIME },
    { "rtc_set_date", CMD_RTC_SET_DATE },
    { "rtc_get",      CMD_RTC_GET      },
    { "rtc_newyear",  CMD_RTC_NEWYEAR  },
    { "oled",         CMD_OLED         },
};

#define CMD_TABLE_LEN   (sizeof cmd_table / sizeof cmd_table[0]) // calcula automáticamente cuántas entradas tiene la tabla

static bool is_separator(char c); // prototipo de la función auxiliar que detecta espacios y saltos de línea

/* Divide una línea en palabras modificándola en el sitio: cada separador se vuelve '\0'.
   La primera palabra se busca en cmd_table; las demás pasan a ser los argumentos.
   Devuelve false si la línea está vacía. */
bool cmd_parse(char *line, cmd_t *cmd)
{
    const char *words[CMD_MAX_ARGS + 1U]; // guarda punteros al inicio de cada palabra (1 comando + hasta 4 argumentos)
    uint8_t word_count = 0U;      // cuántas palabras se han encontrado
    char *cursor = line;         // puntero que recorre la cadena carácter por carácter

    cmd->too_many_args = false; // inicialmente asumimos que no excede el límite de argumentos

    /* 1. Separa la línea en palabras: cada separador se reemplaza por '\0' */
    while (*cursor != '\0') { // recorre hasta llegar al fin de cadena
        if (is_separator(*cursor)) { // si es espacio, tab o fin de línea
            *cursor = '\0';   // lo reemplaza por '\0' para terminar la palabra anterior
            cursor++;          // avanza al siguiente carácter
        } else if (word_count == (CMD_MAX_ARGS + 1U)) { // ya se llenó el cupo (comando + 4 args) y viene otra palabra
            cmd->too_many_args = true; // marca el error por exceso de argumentos
            break;                     // deja de analizar la línea
        } else {
            words[word_count] = cursor; // guarda la dirección donde empieza esta palabra
            word_count++;               // incrementa el conteo de palabras
            while ((*cursor != '\0') && !is_separator(*cursor)) {
                cursor++; // avanza hasta el final de la palabra actual
            }
        }
    }
    if (word_count == 0U) {
        return false;                   /* línea vacía: no había ninguna palabra */
    }

    /* 2. Busca la primera palabra en la tabla de comandos */
    cmd->name = words[0];  // guarda el nombre del comando tal como se escribió
    cmd->id = CMD_UNKNOWN; // por defecto asume que es desconocido
    for (size_t i = 0U; i < CMD_TABLE_LEN; i++) {
        if (strcmp(words[0], cmd_table[i].name) == 0) { // compara texto contra la tabla (0 = son iguales)
            cmd->id = cmd_table[i].id; // guarda el ID encontrado
            break;                     // sale del ciclo porque ya lo encontró
        }
    }

    /* 3. Las palabras restantes son los argumentos */
    cmd->argc = (uint8_t)(word_count - 1U); // resta 1 porque words[0] es el nombre del comando
    for (uint8_t i = 0U; i < cmd->argc; i++) {
        cmd->argv[i] = words[i + 1U]; // copia cada puntero de argumento en cmd->argv
    }
    return true; // análisis exitoso
}

/* Devuelve true para los caracteres que separan palabras: espacio, tabulador y saltos de línea. */
static bool is_separator(char c)
{
    return (c == ' ') || (c == '\t') || (c == '\r') || (c == '\n');
}

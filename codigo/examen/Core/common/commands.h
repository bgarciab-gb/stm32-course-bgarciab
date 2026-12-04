/* Core/common/commands.h — Define qué hace cada comando del intérprete */
#ifndef COMMANDS_H 
#define COMMANDS_H

#include <stddef.h>
#include "cmd_parser.h"

/* Ejecuta el comando 'cmd' y escribe la respuesta (una línea, sin salto de línea final) en 'reply'. */
void commands_execute(const cmd_t *cmd, char *reply, size_t reply_size);

#endif

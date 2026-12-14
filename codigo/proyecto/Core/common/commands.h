/* Core/common/commands.h — Define qué hace cada comando del intérprete */
#ifndef COMMANDS_H 
#define COMMANDS_H

#include <stdbool.h>
#include <stddef.h>
#include "cmd_parser.h"

/* Ejecuta el comando 'cmd' y escribe la respuesta (una línea, sin salto de línea final) en 'reply'. */
void commands_execute(const cmd_t *cmd, char *reply, size_t reply_size);

/* Tareas de los comandos que siguen corriendo después de responder (send y la vigilancia de rtc_newyear).
   Se llama en cada vuelta de app_loop(). Devuelve true si escribió una línea en 'reply' para enviar;
   *finished = true cuando esa fue la última línea (hay que volver a mostrar el prompt). */
bool commands_poll(char *reply, size_t reply_size, bool *finished);

#endif

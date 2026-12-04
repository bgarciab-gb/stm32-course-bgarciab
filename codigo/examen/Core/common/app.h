/* Core/common/app.h — Se declaran las dos funciones que todas las aplicaciones utilizan (en común) */
#ifndef APP_H 
#define APP_H

void app_init(void);   /* Se llama una vez al inicio, después de que el reloj y el heartbeat están corriendo */
void app_loop(void);   /* Se llama siempre en cada pasada del while(1) en main() */

#endif /* #ifndef - #define - #endif  evita que el mismo .h se lea dos veces si varios archivos lo incluyen*/
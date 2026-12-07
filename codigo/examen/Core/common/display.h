/* Core/common/display.h — Las pantallas del OLED (punto 8) y cuándo se redibujan
 *
 * Pantalla "accel": un cuadrado con una bolita que rueda según la inclinación (ejes X, Y del MPU-6050).
 *                   La bolita es llena si Z > 0 (sensor boca arriba) y hueca si Z < 0 (boca abajo).
 *                   A la derecha, los valores de X, Y, Z en g.
 * Pantalla "rtc":   fecha y hora del DS1307 y el estado del servo (PWM en PB8, TIM4_CH3).
 *
 * Se cambia de pantalla con el comando UART "oled accel" / "oled rtc" (o "oled 1" / "oled 2").
 */
#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    DISPLAY_ACCEL = 0,   /* pantalla 1 */
    DISPLAY_RTC,         /* pantalla 2 */
    DISPLAY_COUNT        /* cuántas pantallas hay */
} display_screen_t;

bool             display_init(void);                       /* configura el OLED; false si no responde en 0x3C */
void             display_poll(void);                       /* llamar en cada vuelta de app_loop() */
void             display_set_screen(display_screen_t s);   /* cambia la pantalla (se ve en el siguiente cuadro) */
display_screen_t display_get_screen(void);
bool             display_parse_screen(const char *text, display_screen_t *s);   /* "accel"/"1", "rtc"/"2" */
const char      *display_screen_name(display_screen_t s);
uint32_t         display_fps(void);                        /* imágenes por segundo enviadas al OLED */

#endif /* DISPLAY_H */

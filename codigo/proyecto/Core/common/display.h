/* Core/common/display.h — La pantalla del OLED y cuándo se redibuja
 *
 * Pantalla "accel": un cuadrado con una bolita que rueda según la inclinación (ejes X, Y del MPU-6050).
 *                   La bolita es llena si Z > 0 (sensor boca arriba) y hueca si Z < 0 (boca abajo).
 *                   A la derecha, los valores de X, Y, Z en g.
 *
 * Pantalla "game":  el Breakout (la que se muestra al arrancar). Dibuja la foto que entrega game_get():
 *                   HUD arriba (puntos, nivel, vidas), techo, ladrillos, paleta, bola y los textos de
 *                   cada estado (START, PAUSA, NIVEL n, GAME OVER).
 *
 * Se cambia con el comando "oled game" u "oled accel" (la de accel sirve para revisar el sensor).
 */
#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

bool     display_init(void);                       /* configura el OLED; false si no responde en 0x3C */
void     display_poll(void);                       /* llamar en cada vuelta de app_loop() */
uint32_t display_fps(void);                        /* imágenes por segundo enviadas al OLED */

typedef enum {
    SCREEN_GAME,     /* el juego (por defecto) */
    SCREEN_ACCEL     /* la bolita del acelerómetro */
} display_screen_t;

void             display_set_screen(display_screen_t screen);
display_screen_t display_get_screen(void);

#endif /* DISPLAY_H */

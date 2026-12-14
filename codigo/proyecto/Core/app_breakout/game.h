/* Core/app_breakout/game.h — Lógica del Breakout: máquina de estados, paleta, bola y ladrillos
 *
 * Este módulo NO dibuja ni toca periféricos (solo lee la última muestra del MPU-6050 y HAL_GetTick).
 * Guarda el "estado del juego" en variables; display.c le toma una foto con game_get() y la dibuja.
 *
 * Pantalla 128 x 64 (coordenadas en píxeles, (0,0) arriba a la izquierda):
 *
 *   y  0..7   HUD: puntos, nivel y vidas (texto)
 *   y  9      techo (línea horizontal)
 *   y 12..26  ladrillos: 3 filas x 8 columnas, cada uno de 15 x 4 px con 1 px de separación
 *   y 60..61  paleta (20 x 2 px), se mueve en x con el eje Y del MPU-6050 (control por POSICIÓN)
 *   y > 63    piso: la bola se pierde
 */
#ifndef BREAKOUT_GAME_H
#define BREAKOUT_GAME_H

#include <stdbool.h>
#include <stdint.h>

/* ---- Tamaños de la pantalla de juego (en píxeles) ---- */
#define GAME_WIDTH        128
#define GAME_HEIGHT       64
#define GAME_TOP          10      /* primera fila donde puede estar la bola (el techo se dibuja en y = 9) */

#define BRICK_ROWS        3       /* prueba 2: 3 filas (antes 5) */
#define BRICK_COLS        8
#define BRICK_W           15      /* 8 columnas x 16 px (15 + 1 de separación) = 128 px */
#define BRICK_H           4
#define BRICK_PITCH_X     16      /* distancia entre el inicio de un ladrillo y el siguiente */
#define BRICK_PITCH_Y     5
#define BRICK_TOP         12      /* y del borde de arriba de la primera fila */

#define PADDLE_W          20
#define PADDLE_H          2
#define PADDLE_Y          60

#define BALL_SIZE         2       /* la bola es un cuadrito de 2 x 2 px */

#define GAME_LIVES        3       /* vidas al empezar */
#define GAME_TICK_MS      20U     /* un paso de física cada 20 ms (50 Hz) */

/* ESTADOS: en qué fase del juego estamos (cada uno dura muchos ticks, salvo BALL_LOST) */
typedef enum {
    STATE_READY,        /* la bola espera pegada a la paleta; "start" la lanza */
    STATE_PLAYING,      /* física normal */
    STATE_PAUSED,       /* todo congelado; "pause" (o "start") reanuda */
    STATE_BALL_LOST,    /* la bola tocó el piso: resta una vida y decide (dura una sola pasada) */
    STATE_LEVEL_CLEAR,  /* no quedan ladrillos: muestra "NIVEL n" 1 s y arma el siguiente */
    STATE_GAME_OVER,    /* sin vidas: muestra los puntos; "start" empieza de nuevo */
    STATE_ERROR,        /* estado inválido (valor corrupto): se recupera hacia READY */
    NUM_STATES          /* centinela: cantidad de estados, sirve para validar el rango */
} State_t;

/* Foto del juego para dibujar. display.c solo la lee (puntero a const). */
typedef struct {
    State_t  state;
    uint8_t  level;                          /* 1, 2, 3... */
    uint8_t  lives;
    uint16_t score;
    uint8_t  bricks[BRICK_ROWS][BRICK_COLS]; /* golpes que le faltan a cada ladrillo (0 = roto) */
    uint8_t  bricks_left;                    /* ladrillos que quedan sin romper */
    int16_t  paddle_x;                       /* borde izquierdo de la paleta, en píxeles */
    int16_t  ball_x;                         /* esquina de arriba a la izquierda de la bola, en píxeles */
    int16_t  ball_y;
} game_view_t;

void               game_init(void);           /* arma la partida inicial (nivel 1, 3 vidas) en STATE_READY */
void               game_poll(void);           /* llamar en cada vuelta de app_loop(): corre la máquina de estados */
const game_view_t *game_get(void);            /* estado actual, para dibujarlo o reportarlo */
const char        *game_state_name(State_t s);/* "READY", "PLAYING"... para el comando game */

/* Eventos externos: solo levantan una bandera; la máquina de estados decide qué hacer con ella.
   Hoy los llaman los comandos UART "start" y "pause"; luego los llamarán los botones (EXTI). */
void game_request_start(void);
void game_request_pause(void);

#endif /* BREAKOUT_GAME_H */

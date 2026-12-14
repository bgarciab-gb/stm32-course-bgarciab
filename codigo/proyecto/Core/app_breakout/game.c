/* Core/app_breakout/game.c — Breakout, etapa 1: juego base con una sola bola
 *
 * ========================== IDEA GENERAL ========================== *
 *
 * game_poll() se llama en cada vuelta de app_loop(). Cada vez:
 *   1. get_next_event() revisa banderas y el reloj, y devuelve UN evento (o EV_NONE).
 *   2. El switch de la máquina de estados hace lo que toque según el estado actual y ese evento.
 *
 * Es la misma estructura de la tarea 2 (enum de estados y eventos, state_entry_flag, centinela
 * NUM_STATES), pero aquí los estados son FASES que duran muchos ticks, como en button_debounce().
 *
 * ============================ EVENTOS ============================= *
 *
 *  Evento         | Quién lo produce                      | Prioridad en get_next_event()
 *  ---------------+---------------------------------------+------------------------------
 *  EV_PAUSE       | comando "pause" (luego un botón EXTI) | 1 (la más alta)
 *  EV_START       | comando "start" (luego un botón EXTI) | 2
 *  EV_TICK        | pasaron 20 ms (HAL_GetTick)           | 3
 *  EV_BALL_FLOOR  | physics_step(): la bola tocó el piso  | (interno, lo devuelve la física)
 *  EV_NO_BRICKS   | physics_step(): no quedan ladrillos   | (interno, lo devuelve la física)
 *
 * ============================ ESTADOS ============================= *
 *
 *  Estado            | Al entrar (state_entry_flag)  | Evento -> siguiente estado
 *  ------------------+-------------------------------+-----------------------------------------
 *  STATE_READY       | bola pegada a la paleta       | EV_TICK: mueve paleta y bola juntas
 *                    |                               | EV_START -> PLAYING (lanza la bola)
 *  STATE_PLAYING     | -                             | EV_TICK: paleta + física
 *                    |                               |   EV_BALL_FLOOR -> BALL_LOST
 *                    |                               |   EV_NO_BRICKS  -> LEVEL_CLEAR
 *                    |                               | EV_PAUSE -> PAUSED
 *  STATE_PAUSED      | -                             | EV_PAUSE o EV_START -> PLAYING
 *  STATE_BALL_LOST   | vidas - 1                     | (sin esperar evento) -> READY o GAME_OVER
 *  STATE_LEVEL_CLEAR | nivel + 1, cuenta 1 s         | EV_TICK x 50 -> READY con ladrillos nuevos
 *  STATE_GAME_OVER   | -                             | EV_START -> READY (partida nueva)
 *  STATE_ERROR       | -                             | -> READY
 *
 * ========================= PUNTO FIJO ============================= *
 *
 * La bola se guarda en 1/16 de píxel (FP_SHIFT = 4) usando enteros: 24 = 1,5 px.
 * Así puede avanzar 1 px por tick (50 px/s) sin float. Para dibujar: píxel = valor >> 4 (dividir entre 16).
 * La bola nunca avanza más de ~1 px por tick: menos que los 4 px de alto de un ladrillo,
 * así que no lo puede "atravesar" (tunneling).
 */
#include <stdbool.h>
#include <stdint.h>
#include "stm32f4xx_hal.h"   /* HAL_GetTick() */
#include "app_config.h"
#include "game.h"
#if APP_USE_MPU6050
#include "mpu6050.h"
#endif

/* ---- Punto fijo ---- */
#define FP_SHIFT        4                       /* 1 píxel = 16 unidades */
#define TO_FP(px)       ((int32_t)(px) << FP_SHIFT)
#define FROM_FP(v)      ((int16_t)((v) >> FP_SHIFT))

/* ---- Paleta con el MPU-6050 (control por POSICIÓN) ----
   Inclinar TILT_FULL_MG (0,35 g, unos 20°) lleva la paleta de la mitad al borde.
   (Prueba 1: 500 mg = 30° era demasiado; más pequeño = menos inclinación, pero más sensible.)
   TILT_SIGN es el mismo signo que SCREEN_SIGN_H en display.c (en mi placa: 1). Si la paleta
   se mueve al revés de lo que inclino, se cambia a -1.
   TILT_FILTER_DIV: cada tick el valor filtrado se acerca 1/4 de la distancia a la muestra nueva.
   Más grande = más suave pero con más retraso; más chico = responde rápido pero tiembla. */
#define TILT_FULL_MG     350
#define TILT_SIGN        (1)
#define TILT_FILTER_DIV  4

#define PADDLE_X_MAX     (GAME_WIDTH - PADDLE_W)    /* 108: la paleta no se sale por la derecha */
#define PADDLE_X_CENTER  (PADDLE_X_MAX / 2)     /* 54 */

#define LEVEL_CLEAR_TICKS  50U                  /* 50 x 20 ms = 1 s mostrando "NIVEL n" */
#define POINTS_PER_BRICK   10U

/* EVENTOS: lo que pasó (provocan transiciones entre estados) */
typedef enum {
    EV_NONE,        /* no ha ocurrido nada */
    EV_PAUSE,       /* pidieron pausar o reanudar */
    EV_START,       /* pidieron lanzar la bola / empezar de nuevo */
    EV_TICK,        /* pasaron 20 ms: toca avanzar la física un paso */
    EV_BALL_FLOOR,  /* (interno) la bola cayó por debajo de la paleta */
    EV_NO_BRICKS,   /* (interno) se rompió el último ladrillo */
    NUM_EVENTS      /* centinela */
} Event_t;

/* Ángulos de rebote según la zona de la paleta donde pega la bola (5 zonas de 4 px).
   Todos tienen casi la misma rapidez: sqrt(vx² + vy²) ≈ 16 = 1 px por tick (50 px/s).
   (Prueba 1: ≈ 24 = 1,5 px por tick era demasiado rápido. Para cambiar la rapidez se escalan las dos
   tablas y ball_launch() por el mismo factor.) */
static const int8_t bounce_vx[5] = { -13, -8, 4, 8, 13 };     /* el 4 del centro toma el signo que traía */
static const int8_t bounce_vy[5] = { -9, -14, -15, -14, -9 };

/* ---- Variables del juego ---- */
static game_view_t g;                         /* lo que se dibuja (estado, vidas, ladrillos, posiciones) */
static State_t current_state = STATE_READY;   /* copia de trabajo de g.state */
static uint8_t state_entry_flag = 1U;         /* 1 = acabamos de entrar al estado (hacer su acción de entrada) */

static int32_t ball_fx, ball_fy;              /* posición de la bola en 1/16 px */
static int32_t ball_vx, ball_vy;              /* velocidad en 1/16 px por tick */
static int32_t tilt_filt_mg = 0;              /* eje Y del MPU, filtrado (mili-g) */
static uint32_t last_tick_ms = 0U;            /* instante del último EV_TICK */
static uint8_t level_clear_ticks = 0U;        /* ticks contados dentro de LEVEL_CLEAR */
static int8_t launch_dir = 1;                 /* la bola sale una vez a la derecha y otra a la izquierda */

static volatile bool start_flag = false;      /* la levanta game_request_start() (comando o, luego, botón) */
static volatile bool pause_flag = false;      /* la levanta game_request_pause() */

/* ---- Cabecera de funciones privadas ---- */
static Event_t get_next_event(void);
static void    go_to(State_t next);
static void    new_game(void);
static void    bricks_init(void);
static void    paddle_update(void);
static void    ball_stick_to_paddle(void);
static void    ball_launch(void);
static Event_t physics_step(void);
static bool    hit_bricks(int16_t px, int16_t py);
static bool    hit_paddle(int16_t py_before, int16_t px, int16_t py);
static void    sync_view(void);

/* =========================== API =========================== */

void game_init(void)
{
    new_game();
    last_tick_ms = HAL_GetTick();
}

void game_request_start(void)
{
    start_flag = true;
}

void game_request_pause(void)
{
    pause_flag = true;
}

const game_view_t *game_get(void)
{
    return &g;
}

const char *game_state_name(State_t s)
{
    static const char *const names[NUM_STATES] = {
        "READY", "PLAYING", "PAUSED", "BALL_LOST", "LEVEL_CLEAR", "GAME_OVER", "ERROR"
    };
    return (s < NUM_STATES) ? names[s] : "?";
}

/* ===================== MÁQUINA DE ESTADOS ===================== */

void game_poll(void)
{
    Event_t current_event = get_next_event();   /* un solo evento por pasada, como en la tarea 2 */

    if (current_state >= NUM_STATES) {          /* protección: estado corrupto (fuera del enum) */
        go_to(STATE_ERROR);
    }

    switch (current_state) {

    case STATE_READY:
        if (state_entry_flag) {                 /* entrar: la bola espera sobre la paleta */
            ball_stick_to_paddle();
            state_entry_flag = 0U;
        }
        if (current_event == EV_TICK) {         /* hacer: la paleta se mueve y lleva la bola */
            paddle_update();
            ball_stick_to_paddle();
        } else if (current_event == EV_START) { /* transición: lanzar */
            ball_launch();
            go_to(STATE_PLAYING);
        }
        break;

    case STATE_PLAYING:
        if (state_entry_flag) {
            state_entry_flag = 0U;              /* nada que hacer al entrar */
        }
        if (current_event == EV_TICK) {
            paddle_update();
            Event_t internal = physics_step();  /* mueve la bola y revisa choques */
            if (internal == EV_BALL_FLOOR) {
                go_to(STATE_BALL_LOST);
            } else if (internal == EV_NO_BRICKS) {
                go_to(STATE_LEVEL_CLEAR);
            }
        } else if (current_event == EV_PAUSE) {
            go_to(STATE_PAUSED);
        }
        /* EV_START mientras se juega: se ignora */
        break;

    case STATE_PAUSED:
        if (state_entry_flag) {
            state_entry_flag = 0U;
        }
        /* EV_TICK se descarta: ni la paleta ni la bola se mueven */
        if ((current_event == EV_PAUSE) || (current_event == EV_START)) {
            go_to(STATE_PLAYING);
        }
        break;

    case STATE_BALL_LOST:
        if (state_entry_flag) {                 /* entrar: se pierde una vida */
            if (g.lives > 0U) {
                g.lives--;
            }
            state_entry_flag = 0U;
        }
        /* transición inmediata, sin esperar evento (como los estados de acción de la tarea 2) */
        go_to((g.lives > 0U) ? STATE_READY : STATE_GAME_OVER);
        break;

    case STATE_LEVEL_CLEAR:
        if (state_entry_flag) {                 /* entrar: sube el nivel y empieza a contar 1 s */
            if (g.level < 99U) {
                g.level++;
            }
            level_clear_ticks = 0U;
            state_entry_flag = 0U;
        }
        if (current_event == EV_TICK) {
            level_clear_ticks++;
            if (level_clear_ticks >= LEVEL_CLEAR_TICKS) {
                bricks_init();                  /* etapa 2: aquí se elegirá el dibujo según g.level */
                go_to(STATE_READY);
            }
        }
        break;

    case STATE_GAME_OVER:
        if (state_entry_flag) {
            state_entry_flag = 0U;
        }
        if (current_event == EV_START) {        /* partida nueva */
            new_game();
        }
        break;

    case STATE_ERROR:
    default:                                    /* cualquier valor inesperado cae aquí */
        go_to(STATE_READY);
        break;
    }

    sync_view();                                /* deja la foto lista para display.c */
}

/* Revisa las fuentes de eventos en orden de prioridad y devuelve UNO solo.
   Las banderas se bajan al leerlas para no procesar el mismo evento dos veces. */
static Event_t get_next_event(void)
{
    uint32_t now = HAL_GetTick();

    if (pause_flag) {
        pause_flag = false;
        return EV_PAUSE;
    }
    if (start_flag) {
        start_flag = false;
        return EV_START;
    }
    if ((now - last_tick_ms) >= GAME_TICK_MS) {
        last_tick_ms += GAME_TICK_MS;           /* += y no = now: los ticks no se van atrasando */
        if ((now - last_tick_ms) >= (5U * GAME_TICK_MS)) {
            last_tick_ms = now;                 /* si algo bloqueó el lazo >100 ms, no se "recuperan" ticks de golpe */
        }
        return EV_TICK;
    }
    return EV_NONE;
}

/* Cambia de estado y marca la entrada (para que el nuevo estado haga su acción de entrada) */
static void go_to(State_t next)
{
    current_state = next;
    state_entry_flag = 1U;
}

/* ======================== PARTIDA Y NIVEL ======================== */

static void new_game(void)
{
    g.level = 1U;
    g.lives = GAME_LIVES;
    g.score = 0U;
    g.paddle_x = PADDLE_X_CENTER;
    bricks_init();
    go_to(STATE_READY);
    sync_view();
}

/* Etapa 1: todos los niveles tienen el muro completo de 1 golpe por ladrillo.
   (Etapa 2: dibujos distintos por nivel y ladrillos de 2 golpes.) */
static void bricks_init(void)
{
    for (uint8_t r = 0U; r < BRICK_ROWS; r++) {
        for (uint8_t c = 0U; c < BRICK_COLS; c++) {
            g.bricks[r][c] = 1U;
        }
    }
    g.bricks_left = BRICK_ROWS * BRICK_COLS;
}

/* ============================ PALETA ============================ */

/* Control por POSICIÓN: la inclinación (eje Y del sensor) dice DÓNDE está la paleta.
   0 g -> centro; ±TILT_FULL_MG -> bordes. Es la misma fórmula de la bolita de draw_accel(). */
static void paddle_update(void)
{
#if APP_USE_MPU6050
    mpu6050_accel_t a;

    if (mpu6050_get_latest(&a)) {               /* si no llegan muestras, la paleta se queda donde está */
        tilt_filt_mg += (mpu6050_raw_to_mg(a.y) - tilt_filt_mg) / TILT_FILTER_DIV;
    }
    int32_t x = PADDLE_X_CENTER + (TILT_SIGN * tilt_filt_mg * PADDLE_X_CENTER) / TILT_FULL_MG;
    if (x < 0) {
        x = 0;
    } else if (x > PADDLE_X_MAX) {
        x = PADDLE_X_MAX;
    }
    g.paddle_x = (int16_t)x;
#endif
}

/* ============================= BOLA ============================= */

/* En READY la bola va centrada encima de la paleta */
static void ball_stick_to_paddle(void)
{
    ball_fx = TO_FP(g.paddle_x + PADDLE_W / 2 - BALL_SIZE / 2);
    ball_fy = TO_FP(PADDLE_Y - BALL_SIZE);
}

static void ball_launch(void)
{
    ball_vx = 8 * launch_dir;                   /* zona "un poco a un lado" de la tabla de rebotes */
    ball_vy = -14;
    launch_dir = (int8_t)-launch_dir;
}

/* Un paso de física: mueve primero en X y revisa choques, luego en Y y revisa otra vez.
   Separar los ejes dice qué cara se golpeó: si chocó moviéndose en X, rebota vx; si fue en Y, vy.
   Devuelve EV_BALL_FLOOR, EV_NO_BRICKS o EV_NONE. */
static Event_t physics_step(void)
{
    int16_t px, py;
    int16_t py_before = FROM_FP(ball_fy);

    /* ---- Eje X ---- */
    ball_fx += ball_vx;
    if (ball_fx < 0) {                                          /* pared izquierda */
        ball_fx = 0;
        ball_vx = -ball_vx;
    } else if (ball_fx > TO_FP(GAME_WIDTH - BALL_SIZE)) {           /* pared derecha */
        ball_fx = TO_FP(GAME_WIDTH - BALL_SIZE);
        ball_vx = -ball_vx;
    } else if (hit_bricks(FROM_FP(ball_fx), FROM_FP(ball_fy))) {/* ladrillo por un costado */
        ball_fx -= ball_vx;                                     /* vuelve a donde estaba */
        ball_vx = -ball_vx;
    }

    /* ---- Eje Y ---- */
    ball_fy += ball_vy;
    px = FROM_FP(ball_fx);
    py = FROM_FP(ball_fy);
    if (py < GAME_TOP) {                                        /* techo */
        ball_fy = TO_FP(GAME_TOP);
        ball_vy = -ball_vy;
    } else if (hit_bricks(px, py)) {                            /* ladrillo por arriba o por abajo */
        ball_fy -= ball_vy;
        ball_vy = -ball_vy;
    } else if (hit_paddle(py_before, px, py)) {
        /* ya rebotó dentro de hit_paddle() */
    } else if (py >= GAME_HEIGHT) {                                  /* piso: se perdió */
        return EV_BALL_FLOOR;
    }

    if (g.bricks_left == 0U) {
        return EV_NO_BRICKS;
    }
    return EV_NONE;
}

/* Revisa las 4 esquinas de la bola (px, py) contra los ladrillos.
   Cada ladrillo tocado pierde un golpe (una sola vez aunque lo toquen 2 esquinas).
   Devuelve true si tocó al menos uno. */
static bool hit_bricks(int16_t px, int16_t py)
{
    static const int8_t corner_dx[4] = { 0, BALL_SIZE - 1, 0, BALL_SIZE - 1 };
    static const int8_t corner_dy[4] = { 0, 0, BALL_SIZE - 1, BALL_SIZE - 1 };
    int8_t done[4];                             /* ladrillos ya golpeados en este paso (fila*8 + col) */
    uint8_t n_done = 0U;
    bool hit = false;

    for (uint8_t i = 0U; i < 4U; i++) {
        int16_t x = (int16_t)(px + corner_dx[i]);
        int16_t y = (int16_t)(py + corner_dy[i]);

        if ((y < BRICK_TOP) || (x < 0) || (x >= GAME_WIDTH)) {
            continue;
        }
        int16_t r = (int16_t)((y - BRICK_TOP) / BRICK_PITCH_Y);
        int16_t c = (int16_t)(x / BRICK_PITCH_X);
        if ((r >= BRICK_ROWS) ||
            (((y - BRICK_TOP) % BRICK_PITCH_Y) >= BRICK_H) ||   /* cae en la separación entre filas */
            ((x % BRICK_PITCH_X) >= BRICK_W)) {                 /* cae en la separación entre columnas */
            continue;
        }
        if (g.bricks[r][c] == 0U) {
            continue;                                           /* ya estaba roto */
        }

        int8_t id = (int8_t)(r * BRICK_COLS + c);
        bool repeated = false;
        for (uint8_t k = 0U; k < n_done; k++) {
            if (done[k] == id) {
                repeated = true;
            }
        }
        if (repeated) {
            continue;
        }
        done[n_done++] = id;

        g.bricks[r][c]--;
        if (g.bricks[r][c] == 0U) {                             /* se rompió */
            g.bricks_left--;
            g.score = (uint16_t)(g.score + POINTS_PER_BRICK);
        }
        hit = true;
    }
    return hit;
}

/* Rebote en la paleta: solo si la bola baja, venía por encima y ahora la toca.
   La zona (0..4) donde pega decide el ángulo de salida: centro casi vertical, bordes inclinados. */
static bool hit_paddle(int16_t py_before, int16_t px, int16_t py)
{
    if (ball_vy <= 0) {
        return false;                                           /* va subiendo */
    }
    if ((py_before + BALL_SIZE - 1) >= PADDLE_Y) {
        return false;                                           /* ya estaba al nivel de la paleta: pasó de largo */
    }
    if ((py + BALL_SIZE - 1) < PADDLE_Y) {
        return false;                                           /* todavía no llega */
    }
    if (((px + BALL_SIZE - 1) < g.paddle_x) || (px > (g.paddle_x + PADDLE_W - 1))) {
        return false;                                           /* pasó por un lado */
    }

    int16_t offset = (int16_t)(px + BALL_SIZE / 2 - g.paddle_x);  /* -1 .. PADDLE_W */
    int16_t zone = (int16_t)((offset * 5) / PADDLE_W);
    if (zone < 0) {
        zone = 0;
    } else if (zone > 4) {
        zone = 4;
    }

    ball_fy = TO_FP(PADDLE_Y - BALL_SIZE);                      /* la deja justo encima */
    ball_vy = bounce_vy[zone];
    if (zone == 2) {
        ball_vx = (ball_vx < 0) ? -bounce_vx[2] : bounce_vx[2]; /* centro: conserva el sentido */
    } else {
        ball_vx = bounce_vx[zone];
    }
    return true;
}

/* Copia el estado de trabajo a la "foto" que lee display.c */
static void sync_view(void)
{
    g.state = current_state;
    g.ball_x = FROM_FP(ball_fx);
    g.ball_y = FROM_FP(ball_fy);
}

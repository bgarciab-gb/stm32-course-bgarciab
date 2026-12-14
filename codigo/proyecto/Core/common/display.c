/* Core/common/display.c — Dibuja la pantalla y la envía al OLED sin bloquear
 *
 * Ciclo de trabajo (todo desde app_loop, nada en interrupciones):
 *
 *   ¿el OLED terminó de enviar la imagen anterior y pasaron >= FRAME_PERIOD_MS?
 *       sí -> 1. leer la última muestra del MPU (no toca el bus I2C1)
 *             2. dibujar la pantalla en el framebuffer (RAM, < 1 ms)
 *             3. oled_flush_start(): oled_poll() la envía por DMA en 8 pedazos (~25 ms a 400 kHz)
 *       no -> no hacer nada y retornar enseguida
 *
 * Así el muestreo a 1 kHz (interrupciones de I2C1) y los comandos UART nunca esperan al OLED.
 * Resultado: a 400 kHz, unas 30-40 imágenes por segundo (a 100 kHz eran 9 o 10).
 */
#include <stdio.h>
#include <string.h>
#include "stm32f4xx_hal.h"
#include "app_config.h"
#include "display.h"
#include "oled.h"
#if APP_USE_MPU6050
#include "mpu6050.h"
#endif
#include "game.h"      /* la foto del juego (Core/app_breakout) */

#define FRAME_PERIOD_MS   20U      /* como máximo 50 imágenes por segundo: el límite real lo pone el bus */
#define RETRY_PERIOD_MS   2000U    /* si el OLED no responde, se reintenta cada 2 s */

/* Pantalla del acelerómetro: el cuadrado ocupa la mitad izquierda (64 x 64) */
#define BOX_X       0
#define BOX_Y       0
#define BOX_SIZE    64
#define BOX_CX      (BOX_X + BOX_SIZE / 2)     /* centro del cuadrado */
#define BOX_CY      (BOX_Y + BOX_SIZE / 2)
#define BALL_R      5                          /* radio de la bolita en píxeles */
#define BALL_TRAVEL (BOX_SIZE / 2 - BALL_R - 2)/* recorrido máximo desde el centro: 25 px = 1 g */

/* Orientación del sensor respecto a la pantalla. En mi protoboard el GY-521 quedó girado 90°:
 *   eje Y del sensor -> movimiento horizontal en la pantalla (izquierda/derecha); es el que moverá la paleta
 *   eje X del sensor -> movimiento vertical en la pantalla (arriba/abajo)
 * Sentido: la bolita "rueda hacia abajo", hacia el lado que inclino hacia el suelo. Si en la placa
 * se mueve al revés en alguna dirección, basta cambiar ese signo (1 o -1). */
#define SCREEN_SIGN_H  (1)   /* horizontal, calculado con el eje Y del sensor */
#define SCREEN_SIGN_V  (1)    /* vertical, calculado con el eje X del sensor */

static display_screen_t screen = SCREEN_GAME; /* pantalla que se dibuja */
static bool     started = false;            /* true si display_init() encontró el OLED alguna vez */
static uint32_t last_frame_tick = 0U;
static uint32_t last_retry_tick = 0U;
static uint32_t fps = 0U;
static uint32_t fps_window_start = 0U;
static uint32_t fps_window_frames = 0U;

#if APP_USE_MPU6050
static int32_t filt_x = 0;                  /* X, Y, Z suavizados (mili-g) para que la bolita no tiemble */
static int32_t filt_y = 0;
static int32_t filt_z = 1000;
#endif

static void draw_accel(void);
static void draw_game(void);
static void draw_message(const char *text, uint8_t scale, int16_t y);
static void format_g(int32_t mg, char *out, size_t size);
static int16_t clamp16(int32_t v, int16_t lo, int16_t hi);

/* ---- API --------------------------------------------------------------------- */

bool display_init(void)
{
    started = oled_init();
    last_retry_tick = HAL_GetTick();
    fps_window_start = HAL_GetTick();
    return started;
}

void display_poll(void)
{
    uint32_t now = HAL_GetTick();

    oled_poll();                                         /* 1. avanza el envío por DMA, si hay uno */

    if (!oled_is_present()) {                            /* 2. OLED desconectado: reintenta cada 2 s */
        if ((now - last_retry_tick) >= RETRY_PERIOD_MS) {
            last_retry_tick = now;
            (void)oled_init();
        }
        return;
    }

    if ((now - fps_window_start) >= 1000U) {             /* 3. cuenta las imágenes de cada segundo */
        fps = fps_window_frames;
        fps_window_frames = 0U;
        fps_window_start = now;
    }

    if (oled_is_sending() || ((now - last_frame_tick) < FRAME_PERIOD_MS)) {
        return;                                          /* 4. todavía enviando, o es muy pronto */
    }
    last_frame_tick = now;

    oled_clear();                                        /* 5. dibuja la pantalla nueva en RAM */
    if (screen == SCREEN_ACCEL) {
        draw_accel();
    } else {
        draw_game();
    }
    if (oled_flush_start()) {                            /* 6. y la manda (oled_poll hace el resto) */
        fps_window_frames++;
    }
}

uint32_t display_fps(void)
{
    return fps;
}

void display_set_screen(display_screen_t s)
{
    screen = s;
}

display_screen_t display_get_screen(void)
{
    return screen;
}

/* ---- Pantalla: juego ----------------------------------------------------------- */

/*  P 120      N1     V3     <- HUD (y 0..7)
 *  ------------------------ <- techo (y 9)
 *  [==][==][==][==][==][==][==][==]   <- 5 filas de ladrillos (y 12..36)
 *  ...
 *
 *             ..            <- bola 2x2
 *         ========          <- paleta (y 60..61)
 *
 * Se dibuja TODO desde cero en cada imagen, a partir de la foto game_get(): no hay que borrar
 * la posición vieja de la bola porque oled_clear() ya dejó el framebuffer en negro.
 */
static void draw_game(void)
{
    const game_view_t *v = game_get();
    char text[24];

    /* 1. HUD: puntos a la izquierda, nivel al centro, vidas a la derecha */
    (void)snprintf(text, sizeof text, "P %u", (unsigned)v->score);
    oled_text(0, 0, text, 1);
    (void)snprintf(text, sizeof text, "N%u", (unsigned)v->level);
    oled_text(56, 0, text, 1);
    (void)snprintf(text, sizeof text, "V%u", (unsigned)v->lives);
    oled_text(GAME_WIDTH - 12, 0, text, 1);
    oled_hline(0, GAME_TOP - 1, GAME_WIDTH);                 /* techo */

    /* 2. Ladrillos que siguen vivos */
    for (int16_t r = 0; r < BRICK_ROWS; r++) {
        for (int16_t c = 0; c < BRICK_COLS; c++) {
            if (v->bricks[r][c] != 0U) {
                oled_fill_rect((int16_t)(c * BRICK_PITCH_X), (int16_t)(BRICK_TOP + r * BRICK_PITCH_Y),
                               BRICK_W, BRICK_H, true);
            }
        }
    }

    /* 3. Paleta y bola (en LEVEL_CLEAR y GAME_OVER la bola no se muestra) */
    oled_fill_rect(v->paddle_x, PADDLE_Y, PADDLE_W, PADDLE_H, true);
    if ((v->state != STATE_LEVEL_CLEAR) && (v->state != STATE_GAME_OVER)) {
        oled_fill_rect(v->ball_x, v->ball_y, BALL_SIZE, BALL_SIZE, true);
    }

    /* 4. Texto de cada estado, en la franja libre entre los ladrillos y la paleta */
    switch (v->state) {
    case STATE_READY:
        draw_message("start", 1, 44);
        break;
    case STATE_PAUSED:
        draw_message("PAUSA", 2, 40);
        break;
    case STATE_LEVEL_CLEAR:
        (void)snprintf(text, sizeof text, "NIVEL %u", (unsigned)v->level);
        draw_message(text, 2, 24);
        break;
    case STATE_GAME_OVER:
        draw_message("GAME OVER", 2, 22);
        (void)snprintf(text, sizeof text, "%u puntos", (unsigned)v->score);
        draw_message(text, 1, 42);
        break;
    default:
        break;
    }
}

/* Escribe un texto centrado en x, sobre un recuadro negro (para que se lea encima de los ladrillos) */
static void draw_message(const char *text, uint8_t scale, int16_t y)
{
    int16_t w = (int16_t)(strlen(text) * 6U * scale);
    int16_t x = (int16_t)((GAME_WIDTH - w) / 2);

    oled_fill_rect((int16_t)(x - 2), (int16_t)(y - 2), (int16_t)(w + 3), (int16_t)(8 * scale + 3), false);
    oled_text(x, y, text, scale);
}

/* ---- Pantalla: acelerómetro ------------------------------------------------- */

/*  +----------------+  ACCEL 1kHz
 *  |                |  X +0.12
 *  |       +    o   |  Y -0.03
 *  |                |  Z +0.99
 *  |                |
 *  +----------------+  Z>0 llena
 */
static void draw_accel(void)
{
    char line[16];

    oled_rect(BOX_X, BOX_Y, BOX_SIZE, BOX_SIZE);              /* el cuadrado */
    oled_hline(BOX_CX - 2, BOX_CY, 5);                        /* una cruz pequeña marca el centro (0 g) */
    oled_vline(BOX_CX, BOX_CY - 2, 5);

#if APP_USE_MPU6050
    static uint32_t last_ok_tick = 0U;       /* cuándo llegó la última muestra buena */
    mpu6050_accel_t a;

    if (mpu6050_get_latest(&a)) {
        last_ok_tick = HAL_GetTick();
        /* Filtro pasa-bajos sencillo: cada cuadro se acerca a la mitad de la distancia a la muestra nueva.
           (La muestra es una sola de las 1000 por segundo; sin filtro la bolita vibra con el parlante.) */
        filt_x += (mpu6050_raw_to_mg(a.x) - filt_x) / 2;
        filt_y += (mpu6050_raw_to_mg(a.y) - filt_y) / 2;
        filt_z += (mpu6050_raw_to_mg(a.z) - filt_z) / 2;
    } else if ((HAL_GetTick() - last_ok_tick) >= 1000U) {     /* 1 s sin muestras: de verdad no hay datos */
        oled_text(8, 28, "sin datos", 1);
        oled_text(68, 0, "ACCEL", 1);
        oled_text(68, 16, "revisar", 1);
        oled_text(68, 26, "mpu_rate", 1);
        return;
    }
    /* Si faltan muestras menos de 1 s (el vigilante está reiniciando el bus), se dibuja la última
       posición conocida: un corte de unos milisegundos no hace parpadear la pantalla. */

    /* Posición de la bolita: 1000 mg (1 g) = BALL_TRAVEL píxeles desde el centro, sin salirse del cuadrado */
    int16_t bx = clamp16(BOX_CX + (SCREEN_SIGN_H * filt_y * BALL_TRAVEL) / 1000,   /* horizontal <- eje Y */
                         BOX_X + BALL_R + 2, BOX_X + BOX_SIZE - BALL_R - 3);
    int16_t by = clamp16(BOX_CY + (SCREEN_SIGN_V * filt_x * BALL_TRAVEL) / 1000,   /* vertical <- eje X */
                         BOX_Y + BALL_R + 2, BOX_Y + BOX_SIZE - BALL_R - 3);

    if (filt_z >= 0) {
        oled_fill_circle(bx, by, BALL_R);                     /* Z positivo: bolita llena */
    } else {
        oled_circle(bx, by, BALL_R);                          /* Z negativo: bolita hueca */
    }

    /* Columna de la derecha: valores en g con 2 decimales */
    oled_text(68, 0, "ACCEL 1kHz", 1);
    format_g(filt_x, line, sizeof line);
    oled_text(68, 14, "X", 1);
    oled_text(80, 14, line, 1);
    format_g(filt_y, line, sizeof line);
    oled_text(68, 26, "Y", 1);
    oled_text(80, 26, line, 1);
    format_g(filt_z, line, sizeof line);
    oled_text(68, 38, "Z", 1);
    oled_text(80, 38, line, 1);
    oled_text(68, 54, (filt_z >= 0) ? "Z>0 llena" : "Z<0 hueca", 1);
#else
    oled_text(8, 28, "mpu off", 1);
#endif
}

/* ---- Auxiliares ---------------------------------------------------------------- */

/* mili-g -> "+0.12" (2 decimales, se trunca). El signo va aparte para que -0.05 no salga "0.-05". */
static void format_g(int32_t mg, char *out, size_t size)
{
    char sign = (mg < 0) ? '-' : '+';
    uint32_t abs_mg = (mg < 0) ? (uint32_t)(-mg) : (uint32_t)mg;

    (void)snprintf(out, size, "%c%lu.%02lu", sign,
                   (unsigned long)(abs_mg / 1000U), (unsigned long)((abs_mg % 1000U) / 10U));
}

static int16_t clamp16(int32_t v, int16_t lo, int16_t hi)
{
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return (int16_t)v;
}

/* Core/common/display.c — Dibuja la pantalla elegida y la envía al OLED sin bloquear (punto 8)
 *
 * Ciclo de trabajo (todo desde app_loop, nada en interrupciones):
 *
 *   ¿el OLED terminó de enviar la imagen anterior y pasaron >= 100 ms?
 *       sí -> 1. leer los datos (última muestra del MPU, o la hora del DS1307: ~1 ms)
 *             2. dibujar la pantalla en el framebuffer (RAM, < 1 ms)
 *             3. oled_flush_start(): oled_poll() la envía por DMA en 8 pedazos (~100 ms)
 *       no -> no hacer nada y retornar enseguida
 *
 * Así el muestreo a 1 kHz (interrupciones de I2C1) y los comandos UART nunca esperan al OLED.
 * Resultado: unas 9 o 10 imágenes por segundo, suficiente para ver la bolita moverse.
 */
#include <stdio.h>
#include <string.h>
#include "stm32f4xx_hal.h"
#include "app_config.h"
#include "display.h"
#include "oled.h"
#include "servo.h"
#if APP_USE_MPU6050
#include "mpu6050.h"
#endif
#if APP_USE_RTC
#include "ds1307.h"
#endif

#define FRAME_PERIOD_MS   100U     /* como máximo 10 imágenes por segundo */
#define RETRY_PERIOD_MS   2000U    /* si el OLED no responde, se reintenta cada 2 s */

/* Pantalla del acelerómetro: el cuadrado ocupa la mitad izquierda (64 x 64) */
#define BOX_X       0
#define BOX_Y       0
#define BOX_SIZE    64
#define BOX_CX      (BOX_X + BOX_SIZE / 2)     /* centro del cuadrado */
#define BOX_CY      (BOX_Y + BOX_SIZE / 2)
#define BALL_R      5                          /* radio de la bolita en píxeles */
#define BALL_TRAVEL (BOX_SIZE / 2 - BALL_R - 2)/* recorrido máximo desde el centro: 25 px = 1 g */

/* Sentido del movimiento. La bolita "rueda hacia abajo": si inclino el lado +X hacia el suelo,
   el sensor lee X negativo y la bolita debe ir a la derecha. Si en la placa armada se mueve al
   revés, basta cambiar el signo aquí (1 o -1). */
#define BALL_SIGN_X  (-1)
#define BALL_SIGN_Y  (1)

static display_screen_t screen = DISPLAY_ACCEL;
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
static void draw_rtc(void);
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
    if (screen == DISPLAY_RTC) {
        draw_rtc();
    } else {
        draw_accel();
    }
    if (oled_flush_start()) {                            /* 6. y la manda (oled_poll hace el resto) */
        fps_window_frames++;
    }
}

void display_set_screen(display_screen_t s)
{
    if (s < DISPLAY_COUNT) {
        screen = s;
        last_frame_tick = HAL_GetTick() - FRAME_PERIOD_MS;   /* redibuja en cuanto el OLED esté libre */
    }
}

display_screen_t display_get_screen(void)
{
    return screen;
}

bool display_parse_screen(const char *text, display_screen_t *s)
{
    if ((strcmp(text, "accel") == 0) || (strcmp(text, "1") == 0)) {
        *s = DISPLAY_ACCEL;
    } else if ((strcmp(text, "rtc") == 0) || (strcmp(text, "2") == 0)) {
        *s = DISPLAY_RTC;
    } else {
        return false;
    }
    return true;
}

const char *display_screen_name(display_screen_t s)
{
    return (s == DISPLAY_RTC) ? "rtc" : "accel";
}

uint32_t display_fps(void)
{
    return fps;
}

/* ---- Pantalla 1: acelerómetro ------------------------------------------------- */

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
    int16_t bx = clamp16(BOX_CX + (BALL_SIGN_X * filt_x * BALL_TRAVEL) / 1000,
                         BOX_X + BALL_R + 2, BOX_X + BOX_SIZE - BALL_R - 3);
    int16_t by = clamp16(BOX_CY + (BALL_SIGN_Y * filt_y * BALL_TRAVEL) / 1000,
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

/* ---- Pantalla 2: reloj y servo ---------------------------------------------------- */

/*  RTC sab 06/12/2026
 *    14:30:05          (letras dobles)
 *  -------------------
 *  SERVO PB8  barrido      ("barrido" solo si servo_sweep está activo)
 *  90 grados  1500us
 */
static void draw_rtc(void)
{
    char line[32];

#if APP_USE_RTC
    static const char *const dias[8] = { "???", "lun", "mar", "mie", "jue", "vie", "sab", "dom" };
    ds1307_time_t t;

    if (ds1307_read(&t)) {                                    /* ~1 ms: 7 bytes a 100 kHz */
        (void)snprintf(line, sizeof line, "RTC %s %02u/%02u/20%02u",
                       dias[(t.day_of_week <= 7U) ? t.day_of_week : 0U], t.date, t.month, t.year);
        oled_text(0, 0, line, 1);
        (void)snprintf(line, sizeof line, "%02u:%02u:%02u", t.hours, t.minutes, t.seconds);
        oled_text(16, 12, line, 2);                           /* 8 letras x 12 px = 96 px de ancho */
        if (!t.running) {
            oled_text(0, 30, "detenido: CH = 1", 1);
        }
    } else {
        oled_text(0, 0, "RTC", 1);
        oled_text(0, 14, "sin respuesta", 1);
        oled_text(0, 24, "en 0x68 (i2c2)", 1);
    }
#else
    oled_text(0, 0, "RTC off", 1);
#endif

    oled_hline(0, 40, OLED_WIDTH);                            /* línea que separa reloj y servo */

    /* Servo: ángulo actual y el ancho de pulso que TIM4_CH3 está generando en PB8 */
    oled_text(0, 44, (servo_get_sweep_speed() > 0U) ? "SERVO PB8  barrido" : "SERVO MG996R PB8", 1);
    if (servo_is_on()) {
        (void)snprintf(line, sizeof line, "%3lu grados %4luus",
                       (unsigned long)servo_get_angle(), (unsigned long)servo_get_pulse_us());
    } else {
        (void)snprintf(line, sizeof line, "apagado (sin pulso)");
    }
    oled_text(0, 55, line, 1);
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

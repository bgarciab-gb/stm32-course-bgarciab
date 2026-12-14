/* Core/common/oled.c — Controlador SSD1306: configuración, dibujo en RAM y envío por DMA (punto 8)
 *
 * Protocolo I2C del SSD1306 (datasheet SSD1306, §8.1.5): después de la dirección va un
 * "byte de control" que dice qué son los bytes que siguen:
 *   0x00 -> comandos     0x40 -> datos de imagen (GDDRAM)
 * Por eso se usa HAL_I2C_Mem_Write: el "registro" es el byte de control.
 */
#include <string.h>
#include "stm32f4xx_hal.h"
#include "oled.h"
#include "oled_font.h"
#include "i2c2.h"            /* funciones del bus I2C2 (i2c2.c) */

#define OLED_CTRL_CMD    0x00U   /* los bytes que siguen son comandos */
#define OLED_CTRL_DATA   0x40U   /* los bytes que siguen son píxeles */
#define OLED_COL_OFFSET  0U      /* SSD1306 = 0. Si fuera un SH1106 (pantallas de 1.3") sería 2 */

/* Framebuffer: fb[página][columna]. 8 x 128 = 1024 bytes. El DMA lee de aquí. */
static uint8_t fb[OLED_PAGES][OLED_WIDTH];

/* Estado del envío por páginas (máquina de estados que avanza en oled_poll) */
typedef enum {
    TX_IDLE,        /* nada que enviar */
    TX_PAGE_CMD,    /* toca enviar "ir a la página N, columna 0" */
    TX_PAGE_DATA,   /* toca enviar los 128 bytes de la página N */
    TX_LAST_WAIT    /* se lanzó la última página: esperar a que el DMA termine */
} tx_state_t;

static tx_state_t tx_state = TX_IDLE;
static uint8_t    tx_page = 0U;          /* página que se está enviando (0..7) */
static uint8_t    page_cmd[3];           /* comandos de posición; static: el DMA los lee después de retornar */
static bool       present = false;
static uint32_t   frames = 0U;
static uint32_t   errors = 0U;
static uint32_t   piece_tick = 0U;       /* HAL_GetTick() cuando arrancó el pedazo actual */
#define PIECE_TIMEOUT_MS  50U            /* un pedazo dura ~12 ms: si pasan 50 ms, el bus se colgó */

/* Secuencia de arranque para 128x64 (datasheet SSD1306, §10 "Command Table" y la
   "Software Configuration" de la nota de aplicación). Cada comando con su valor al lado. */
static const uint8_t init_cmds[] = {
    0xAE,           /* display apagado mientras se configura */
    0xD5, 0x80,     /* reloj interno: divisor 1, frecuencia por defecto */
    0xA8, 0x3F,     /* multiplex = 64 filas (0x3F = 63) */
    0xD3, 0x00,     /* sin desplazamiento vertical */
    0x40,           /* la RAM empieza en la fila 0 */
    0x8D, 0x14,     /* charge pump encendida: el módulo genera solo los ~7 V del panel */
    0x20, 0x02,     /* modo de direccionamiento por páginas (se elige la página antes de cada envío) */
    0xA1,           /* columna 127 a la izquierda: corrige el espejo horizontal del módulo */
    0xC8,           /* barrido de filas invertido: corrige el espejo vertical */
    0xDA, 0x12,     /* configuración de pines COM para 128x64 */
    0x81, 0xCF,     /* contraste */
    0xD9, 0xF1,     /* precarga (con charge pump interna) */
    0xDB, 0x40,     /* nivel VCOMH */
    0xA4,           /* mostrar el contenido de la RAM (A5 encendería todo) */
    0xA6,           /* normal: bit 1 = píxel encendido (A7 invierte) */
    0x2E,           /* sin scroll */
    0xAF            /* display encendido */
};

/* ---- Configuración y envío ------------------------------------------------- */

/* Configura el SSD1306 y borra la pantalla. Es bloqueante (~3 ms), por eso solo se usa al arrancar
   o para reintentar si el OLED se conectó tarde. */
bool oled_init(void)
{
    present = false;
    tx_state = TX_IDLE;
    if (!i2c2_wait_free(20U) || !i2c2_is_device_ready(OLED_ADDR_7BIT)) {
        return false;                               /* nadie contesta en 0x3C */
    }
    if (!i2c2_mem_write(OLED_ADDR_7BIT, OLED_CTRL_CMD, init_cmds, sizeof init_cmds)) {
        return false;
    }
    present = true;
    oled_clear();
    (void)oled_flush_start();                       /* la pantalla queda negra mientras llega la primera imagen */
    return true;
}

bool oled_is_present(void)
{
    return present;
}

/* Pide enviar el framebuffer. No envía nada todavía: oled_poll() lo hará por pedazos. */
bool oled_flush_start(void)
{
    if (!present || (tx_state != TX_IDLE)) {
        return false;
    }
    tx_page = 0U;
    tx_state = TX_PAGE_CMD;
    return true;
}

bool oled_is_sending(void)
{
    return tx_state != TX_IDLE;
}

/* Avanza el envío un paso cada vez que el bus está libre. Nunca espera:
   si el DMA sigue ocupado con el pedazo anterior, retorna enseguida. */
void oled_poll(void)
{
    if (tx_state == TX_IDLE) {
        return;                                     /* nada que enviar */
    }
    if (i2c2_is_busy()) {                           /* el DMA no ha terminado el pedazo anterior */
        if ((HAL_GetTick() - piece_tick) >= PIECE_TIMEOUT_MS) {
            i2c2_recover();                         /* no terminará nunca: desbloquea el bus */
            errors++;
            present = false;                        /* display.c reintenta oled_init() en 2 s */
            tx_state = TX_IDLE;
        }
        return;
    }
    piece_tick = HAL_GetTick();                     /* el pedazo que se lance ahora empieza aquí */

    switch (tx_state) {
    case TX_PAGE_CMD:                               /* "ve a la página N, columna 0" (3 comandos) */
        page_cmd[0] = (uint8_t)(0xB0U | tx_page);                       /* página N */
        page_cmd[1] = (uint8_t)(0x00U | (OLED_COL_OFFSET & 0x0FU));     /* columna, nibble bajo */
        page_cmd[2] = (uint8_t)(0x10U | (OLED_COL_OFFSET >> 4));        /* columna, nibble alto */
        if (!i2c2_mem_write_dma(OLED_ADDR_7BIT, OLED_CTRL_CMD, page_cmd, sizeof page_cmd)) {
            break;                                  /* falló: se maneja abajo */
        }
        tx_state = TX_PAGE_DATA;
        return;

    case TX_PAGE_DATA:                              /* los 128 bytes de la página N */
        if (!i2c2_mem_write_dma(OLED_ADDR_7BIT, OLED_CTRL_DATA, fb[tx_page], OLED_WIDTH)) {
            break;
        }
        tx_page++;
        tx_state = (tx_page < OLED_PAGES) ? TX_PAGE_CMD : TX_LAST_WAIT;
        return;

    case TX_LAST_WAIT:                              /* el DMA terminó la página 7: imagen completa */
        frames++;
        tx_state = TX_IDLE;
        return;

    case TX_IDLE:
    default:
        return;
    }

    /* Solo se llega aquí si un envío no pudo arrancar (NACK: OLED desconectado).
       Se abandona la imagen; display.c volverá a intentar oled_init() más tarde. */
    errors++;
    present = false;
    tx_state = TX_IDLE;
}

uint32_t oled_frame_count(void)
{
    return frames;
}

uint32_t oled_error_count(void)
{
    return errors;
}

/* ---- Dibujo en el framebuffer ------------------------------------------------ */

void oled_clear(void)
{
    memset(fb, 0, sizeof fb);
}

/* Enciende o apaga un píxel: página y / 8, bit y % 8 dentro del byte de la columna x */
void oled_pixel(int16_t x, int16_t y, bool on)
{
    if ((x < 0) || (x >= OLED_WIDTH) || (y < 0) || (y >= OLED_HEIGHT)) {
        return;
    }
    if (on) {
        fb[y / 8][x] |= (uint8_t)(1U << (y % 8));
    } else {
        fb[y / 8][x] &= (uint8_t)~(1U << (y % 8));
    }
}

void oled_hline(int16_t x, int16_t y, int16_t w)
{
    for (int16_t i = 0; i < w; i++) {
        oled_pixel((int16_t)(x + i), y, true);
    }
}

void oled_vline(int16_t x, int16_t y, int16_t h)
{
    for (int16_t i = 0; i < h; i++) {
        oled_pixel(x, (int16_t)(y + i), true);
    }
}

void oled_rect(int16_t x, int16_t y, int16_t w, int16_t h)
{
    oled_hline(x, y, w);
    oled_hline(x, (int16_t)(y + h - 1), w);
    oled_vline(x, y, h);
    oled_vline((int16_t)(x + w - 1), y, h);
}

/* Rectángulo relleno: enciende (on = true) o apaga (on = false) todos sus píxeles.
   Apagar sirve para abrir un "hueco" negro y escribir texto encima de lo ya dibujado. */
void oled_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, bool on)
{
    for (int16_t j = 0; j < h; j++) {
        for (int16_t i = 0; i < w; i++) {
            oled_pixel((int16_t)(x + i), (int16_t)(y + j), on);
        }
    }
}

/* Círculo por el algoritmo del punto medio (Bresenham): solo sumas y restas de enteros.
   Se calcula un octavo del círculo y se refleja en los otros 7. */
void oled_circle(int16_t cx, int16_t cy, int16_t r)
{
    int16_t x = r;
    int16_t y = 0;
    int16_t err = (int16_t)(1 - r);

    while (x >= y) {
        oled_pixel((int16_t)(cx + x), (int16_t)(cy + y), true);
        oled_pixel((int16_t)(cx + y), (int16_t)(cy + x), true);
        oled_pixel((int16_t)(cx - y), (int16_t)(cy + x), true);
        oled_pixel((int16_t)(cx - x), (int16_t)(cy + y), true);
        oled_pixel((int16_t)(cx - x), (int16_t)(cy - y), true);
        oled_pixel((int16_t)(cx - y), (int16_t)(cy - x), true);
        oled_pixel((int16_t)(cx + y), (int16_t)(cy - x), true);
        oled_pixel((int16_t)(cx + x), (int16_t)(cy - y), true);
        y++;
        if (err < 0) {
            err = (int16_t)(err + 2 * y + 1);
        } else {
            x--;
            err = (int16_t)(err + 2 * (y - x) + 1);
        }
    }
}

/* Círculo relleno: para cada fila dy, una línea horizontal de ancho 2*dx con dx² + dy² <= r² */
void oled_fill_circle(int16_t cx, int16_t cy, int16_t r)
{
    for (int16_t dy = (int16_t)-r; dy <= r; dy++) {
        int16_t dx = 0;
        while (((dx + 1) * (dx + 1) + dy * dy) <= (r * r)) {
            dx++;
        }
        oled_hline((int16_t)(cx - dx), (int16_t)(cy + dy), (int16_t)(2 * dx + 1));
    }
}

/* Escribe texto con la fuente de 5x7 (oled_font.h). Cada letra ocupa una celda de 6x8 píxeles
   (5 de letra + 1 de espacio). Con scale = 2 cada píxel se dibuja como un cuadrito de 2x2. */
void oled_text(int16_t x, int16_t y, const char *text, uint8_t scale)
{
    if (scale == 0U) {
        scale = 1U;
    }
    while (*text != '\0') {
        char c = *text;
        if ((c < OLED_FONT_FIRST) || (c > OLED_FONT_LAST)) {
            c = '?';                                /* sin tildes ni ñ: la fuente es ASCII */
        }
        const uint8_t *glyph = oled_font5x7[(uint8_t)(c - OLED_FONT_FIRST)];
        for (int16_t col = 0; col < 5; col++) {
            for (int16_t row = 0; row < 8; row++) {
                if ((glyph[col] >> row) & 1U) {     /* bit 0 = fila de arriba, igual que la RAM del SSD1306 */
                    for (uint8_t sx = 0U; sx < scale; sx++) {
                        for (uint8_t sy = 0U; sy < scale; sy++) {
                            oled_pixel((int16_t)(x + col * scale + sx), (int16_t)(y + row * scale + sy), true);
                        }
                    }
                }
            }
        }
        x = (int16_t)(x + 6 * scale);
        text++;
    }
}

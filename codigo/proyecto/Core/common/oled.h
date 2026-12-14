/* Core/common/oled.h — OLED 0.96" 128x64 (GME12864, controlador SSD1306) por I2C2 (punto 8)
 *
 * Conexión (bus I2C2, ver i2c2.h):
 *   OLED VCC -> 3V3    OLED GND -> GND
 *   OLED SCL -> PB10 (D6)    OLED SDA -> PB9 (D14)    dirección 0x3C
 *
 * Cómo funciona:
 *   1. El programa dibuja en una copia de la pantalla en RAM (framebuffer de 128 x 64 bits = 1024 bytes).
 *      Dibujar no toca el bus: solo cambia bits en RAM.
 *   2. oled_flush_start() pide enviar esa copia al OLED. oled_poll() (llamada desde app_loop) la
 *      envía por DMA en 8 pedazos, uno por "página" (franja de 8 filas): ~3 ms cada uno a 400 kHz,
 *      ~25 ms la imagen completa (a 100 kHz serían ~12 ms y ~100 ms). La CPU no espera: entre pedazos el bus queda libre.
 *
 * Memoria del SSD1306 (datasheet SSD1306, §8.7 "Graphic Display Data RAM"):
 *   8 páginas x 128 columnas. Cada byte es una columna de 8 píxeles verticales, bit 0 = el de arriba.
 *   Píxel (x, y) -> página y / 8, columna x, bit y % 8.
 */
#ifndef OLED_H
#define OLED_H

#include <stdbool.h>
#include <stdint.h>

#define OLED_ADDR_7BIT   0x3CU   /* pin D/C# del SSD1306 a GND (algunos módulos traen 0x3D) */
#define OLED_WIDTH       128
#define OLED_HEIGHT      64
#define OLED_PAGES       (OLED_HEIGHT / 8)

/* ---- Configuración y envío ---- */
bool     oled_init(void);              /* configura el SSD1306 (bloqueante, ~3 ms); false si no responde */
bool     oled_is_present(void);        /* true si el último oled_init() o envío funcionó */
bool     oled_flush_start(void);       /* empieza a enviar el framebuffer; false si ya hay un envío en curso */
bool     oled_is_sending(void);        /* true mientras se envían las 8 páginas */
void     oled_poll(void);              /* avanza el envío: llamar en cada vuelta de app_loop() */
uint32_t oled_frame_count(void);       /* imágenes completas enviadas desde el arranque */
uint32_t oled_error_count(void);       /* envíos que fallaron (OLED desconectado, bus ocupado...) */

/* ---- Dibujo en el framebuffer (no tocan el bus) ----
   Coordenadas: (0, 0) arriba a la izquierda; x crece a la derecha, y hacia abajo.
   Lo que cae fuera de la pantalla se ignora. */
void oled_clear(void);
void oled_pixel(int16_t x, int16_t y, bool on);
void oled_hline(int16_t x, int16_t y, int16_t w);
void oled_vline(int16_t x, int16_t y, int16_t h);
void oled_rect(int16_t x, int16_t y, int16_t w, int16_t h);          /* solo el borde */
void oled_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, bool on); /* relleno; on = false lo borra */
void oled_circle(int16_t cx, int16_t cy, int16_t r);                  /* solo el borde */
void oled_fill_circle(int16_t cx, int16_t cy, int16_t r);             /* relleno */
void oled_text(int16_t x, int16_t y, const char *text, uint8_t scale);/* letras de 5x7 en celdas de 6x8; scale 1 o 2 */

#endif /* OLED_H */

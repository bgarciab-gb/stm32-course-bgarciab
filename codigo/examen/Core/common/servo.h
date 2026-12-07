/* Core/common/servo.h — Servomotor MG996R en PB8 (TIM4_CH3, 50 Hz): ángulo, pulso y barrido (punto 7) */
#ifndef SERVO_H
#define SERVO_H

#include <stdbool.h>
#include <stdint.h>

#define SERVO_MIN_US        500U    /* pulso para   0 grados (0.5 ms), medido con servo_us en mi MG996R */
#define SERVO_MAX_US        2050U   /* pulso para 180 grados (2.05 ms), medido: más arriba vibra contra el tope */
#define SERVO_MAX_DEG       180U    /* recorrido total */
#define SERVO_START_DEG     90U     /* posición al encender: centro (500 + 1550 / 2 = 1275 us) */
#define SERVO_MAX_SPEED     360U    /* velocidad máxima del barrido, en grados por segundo */

void     servo_init(void);                       /* Arranca el PWM de 50 Hz con el servo en 90 grados */
bool     servo_set_angle(uint32_t deg);          /* 0..180 grados; detiene el barrido. false si está fuera de rango */
bool     servo_set_pulse_us(uint32_t us);        /* SERVO_MIN_US..SERVO_MAX_US (500..2050 us) directo a CCR3; detiene el barrido */
bool     servo_sweep(uint32_t deg_per_s);        /* barrido 0 <-> 180 a esa velocidad (1..360); 0 lo detiene */
void     servo_off(void);                        /* sin pulsos: el servo queda suelto (no hace fuerza) */
void     servo_poll(void);                       /* se llama en cada vuelta de app_loop(): avanza el barrido */

uint32_t servo_get_angle(void);                  /* ángulo actual en grados (redondeado) */
uint32_t servo_get_pulse_us(void);               /* pulso actual en us (0 si está apagado) */
uint32_t servo_get_sweep_speed(void);            /* grados por segundo del barrido (0 = sin barrido) */
bool     servo_is_on(void);                      /* true si se están enviando pulsos */

#endif

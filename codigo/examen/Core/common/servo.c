/* Core/common/servo.c — Servomotor MG996R (punto 7): convierte ángulos en anchos de pulso
 *
 * El servo no mira la frecuencia ni el duty: mira cuánto dura el pulso en alto, que se repite
 * cada 20 ms. Esa duración le dice a qué ángulo ir. El datasheet da un rango nominal (1 a 2 ms),
 * pero cada servo es distinto: los extremos de MI MG996R los medí con el comando servo_us
 * (en 0.5 ms funciona bien; por encima de ~2.05 ms vibra contra su tope mecánico):
 *
 *        0.500 ms  ->   0 grados   (SERVO_MIN_US)
 *        1.275 ms  ->  90 grados   (centro)
 *        2.050 ms  -> 180 grados   (SERVO_MAX_US)
 *
 * Es una recta (regla de tres): pulso_us = MIN + angulo x (MAX - MIN) / 180
 *                                        = 500 + angulo x 1550 / 180 = 500 + angulo x 8.61 us
 *   Ejemplo: 45 grados -> 500 + 45 x 1550 / 180 = 500 + 387 = 887 us
 *
 * Como el contador de TIM4 cuenta en pasos de 1 us (ver pwm.c), CCR3 = pulso_us directamente.
 * Resolución: 1 us / 8.61 us por grado = 0.12 grados por cuenta.
 * Banda muerta del MG996R = 5 us (datasheet): un grado (8.61 us) es mayor, así que cada grado
 * que se pide sí mueve el servo.
 *
 * Barrido: servo_poll() se llama desde app_loop() y nunca espera. Cada 20 ms (un periodo del PWM,
 * no tiene sentido cambiar CCR3 más rápido) mueve la posición según el tiempo que pasó de verdad:
 *   avance (milésimas de grado) = velocidad (grados/s) x tiempo (ms)
 * La posición se guarda en milésimas de grado para que velocidades bajas (1 grado/s = 0.02 grados
 * cada 20 ms) no se pierdan al redondear.
 */
#include "stm32f4xx_hal.h"
#include "servo.h"
#include "pwm.h"

#define SERVO_MAX_MDEG      (SERVO_MAX_DEG * 1000U)     /* 180000 milésimas de grado */
#define SERVO_POLL_MS       20U                         /* un periodo del PWM */

static uint32_t position_mdeg = SERVO_START_DEG * 1000U; /* posición actual en milésimas de grado */
static bool     servo_on      = false;                   /* true: CCR3 tiene un pulso válido */
static uint32_t sweep_speed   = 0U;                      /* grados por segundo; 0 = sin barrido */
static bool     sweep_up      = true;                    /* sentido del barrido: true = hacia 180 */
static uint32_t sweep_last_ms = 0U;                      /* HAL_GetTick() del último paso del barrido */

static uint32_t mdeg_to_us(uint32_t mdeg);
static void     apply_position(void);

/* Arranca TIM4_CH3 a 50 Hz con el pulso del centro (1275 us = 90 grados). */
void servo_init(void)
{
    position_mdeg = SERVO_START_DEG * 1000U;
    pwm_init(mdeg_to_us(position_mdeg));
    servo_on = true;
    sweep_speed = 0U;
}

/* Mueve el servo a 'deg' grados (0..180). Cualquier orden manual detiene el barrido. */
bool servo_set_angle(uint32_t deg)
{
    if (deg > SERVO_MAX_DEG) {
        return false;
    }
    sweep_speed = 0U;
    position_mdeg = deg * 1000U;
    apply_position();
    return true;
}

/* Escribe el pulso directamente (SERVO_MIN_US..SERVO_MAX_US). Sirve para calibrar: si en un extremo el servo
   zumba contra su tope mecánico, se busca el valor donde deja de zumbar y se ajustan SERVO_MIN_US/MAX_US.
   El ángulo se recalcula a partir del pulso: angulo = (us - MIN) x 180 / (MAX - MIN). */
bool servo_set_pulse_us(uint32_t us)
{
    if ((us < SERVO_MIN_US) || (us > SERVO_MAX_US)) {
        return false;
    }
    sweep_speed = 0U;
    position_mdeg = ((us - SERVO_MIN_US) * SERVO_MAX_MDEG) / (SERVO_MAX_US - SERVO_MIN_US);
    servo_on = pwm_set_pulse_us(us);
    return servo_on;
}

/* Empieza (1..360 grados/s) o detiene (0) el barrido entre 0 y 180 grados. Arranca desde la
   posición actual; si el servo estaba apagado, lo vuelve a encender ahí mismo. */
bool servo_sweep(uint32_t deg_per_s)
{
    if (deg_per_s > SERVO_MAX_SPEED) {
        return false;
    }
    sweep_speed = deg_per_s;
    if (deg_per_s > 0U) {
        sweep_last_ms = HAL_GetTick();
        apply_position();
    }
    return true;
}

/* CCR3 = 0: la salida queda siempre en bajo. Sin pulsos el MG996R deja de corregir su posición
   y se puede girar con la mano. Cualquier comando de ángulo lo vuelve a encender. */
void servo_off(void)
{
    sweep_speed = 0U;
    (void)pwm_set_pulse_us(0U);
    servo_on = false;
}

/* Avanza el barrido. No espera nunca: si no han pasado 20 ms, retorna enseguida. */
void servo_poll(void)
{
    uint32_t now;
    uint32_t elapsed;
    uint32_t step;

    if (sweep_speed == 0U) {
        return;
    }
    now = HAL_GetTick();
    elapsed = now - sweep_last_ms;          /* resta sin signo: funciona aunque HAL_GetTick() dé la vuelta */
    if (elapsed < SERVO_POLL_MS) {
        return;
    }
    sweep_last_ms = now;
    step = sweep_speed * elapsed;           /* grados/s x ms = milésimas de grado */

    if (sweep_up) {
        if ((SERVO_MAX_MDEG - position_mdeg) <= step) {   /* llegó a 180: rebota */
            position_mdeg = SERVO_MAX_MDEG;
            sweep_up = false;
        } else {
            position_mdeg += step;
        }
    } else {
        if (position_mdeg <= step) {                      /* llegó a 0: rebota */
            position_mdeg = 0U;
            sweep_up = true;
        } else {
            position_mdeg -= step;
        }
    }
    apply_position();
}

uint32_t servo_get_angle(void)
{
    return (position_mdeg + 500U) / 1000U;  /* +500 para redondear al grado más cercano */
}

uint32_t servo_get_pulse_us(void)
{
    return servo_on ? pwm_get_pulse_us() : 0U;
}

uint32_t servo_get_sweep_speed(void)
{
    return sweep_speed;
}

bool servo_is_on(void)
{
    return servo_on;
}

/* ---- Auxiliares ---------------------------------------------------------------- */

/* milésimas de grado -> us: MIN + mdeg x (MAX - MIN) / 180000. El producto máximo es 180000 x 1550 =
   279 000 000, cabe en uint32_t (máximo ~4 290 000 000). */
static uint32_t mdeg_to_us(uint32_t mdeg)
{
    return SERVO_MIN_US + (mdeg * (SERVO_MAX_US - SERVO_MIN_US)) / SERVO_MAX_MDEG;
}

/* Escribe en CCR3 el pulso de la posición actual. */
static void apply_position(void)
{
    servo_on = pwm_set_pulse_us(mdeg_to_us(position_mdeg));
}

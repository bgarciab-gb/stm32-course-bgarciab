/* Core/common/mpu6050.c — I2C1, configuración del MPU-6050 y muestreo a 1 kHz por interrupción
 *
 * Etapa 1: funciones bloqueantes (read_reg, write_reg, read_accel, scan) para probar el sensor
 *          desde comandos, como los checkpoints C, D, E y F del profesor.
 * Etapa 2 (punto 6A): el MPU marca el ritmo. Cada 1 ms sube su pin INT (PB0); la EXTI0 interrumpe
 *          a la CPU, que arranca una lectura I2C por interrupción de los 6 bytes de aceleración.
 *          Cuando la lectura termina (HAL_I2C_MemRxCpltCallback) la muestra se guarda.
 * Etapa 3 (punto 6B): si hay una captura activa, cada muestra también se guarda en los arreglos
 *          capture_x/y/z de 512 posiciones hasta llenarlos.
 *
 * Diferencia con la guía del profesor: él llama a Error_Handler() si el sensor no responde.
 * Aquí las funciones del sensor devuelven false, para que el comando muestre un error por
 * UART en vez de congelar la tarjeta. Error_Handler() solo se usa si falla la configuración
 * del periférico I2C1 (eso sería un error de código, no de cableado).
 */
#include "stm32f4xx_hal.h"
#include "system.h"
#include "mpu6050.h"
#include "i2c_recover.h"

#define I2C_TIMEOUT_MS      10U     /* espera máxima por transacción (como el profesor) */
#define MPU6050_ADDR_HAL    (MPU6050_ADDR_7BIT << 1)  /* la HAL pide la dirección corrida 1 bit: 0x68 -> 0xD0 */

static I2C_HandleTypeDef hi2c1;          /* manejador de I2C1 */
static bool    mpu_ready = false;        /* true si mpu6050_init() terminó bien */
static uint8_t mpu_who_am_i = 0U;        /* último valor leído de WHO_AM_I */

/* ---- Estado del muestreo a 1 kHz ----
   volatile: estas variables las cambian las interrupciones; sin volatile el compilador podría
   guardar una copia en un registro de la CPU y app_loop() nunca vería el valor nuevo. */
#define INT_PORT            GPIOB
#define INT_PIN             GPIO_PIN_0   /* PB0 (A3) <- INT del GY-521 */
#define LATEST_MAX_AGE_MS   100U         /* si no llega muestra en 100 ms, el muestreo está detenido */

static volatile bool     stream_on = false;    /* true: cada pulso INT arranca una lectura */
static volatile bool     read_busy = false;    /* true: hay una lectura I2C por interrupción en curso */
static uint8_t           rx_buf[6];            /* aquí la HAL deja los 6 bytes de cada lectura */
static volatile mpu6050_accel_t latest;        /* última muestra completa */
static volatile uint32_t latest_tick = 0U;     /* HAL_GetTick() de la última muestra */
static volatile uint32_t count_total = 0U;     /* muestras desde el arranque */
static volatile uint32_t count_lost = 0U;      /* INT con la lectura anterior todavía en curso */
static volatile uint32_t count_noise = 0U;     /* flancos demasiado seguidos para ser muestras reales */
static uint32_t          last_edge_cycles = 0U;   /* DWT->CYCCNT del último flanco aceptado */
/* Entre dos muestras reales hay 1 ms = 100 000 ciclos a 100 MHz. Un flanco que llega antes de
   500 µs (50 000 ciclos) del anterior no puede ser una muestra nueva: es ruido o rebote. */
#define MIN_EDGE_CYCLES     (SystemCoreClock / 2000U)
static volatile uint32_t count_errors = 0U;    /* lecturas por interrupción fallidas */
static volatile uint32_t rate_hz = 0U;         /* muestras en el último segundo completo */
static uint32_t          rate_window_start = 0U;  /* inicio de la ventana de 1 s (solo lo usa la ISR) */
static uint32_t          rate_window_count = 0U;  /* muestras dentro de la ventana actual */

/* ---- Captura (punto 6B) ----
   Un arreglo por eje, int16_t: es el formato exacto del sensor (16 bits con signo).
   3 ejes x 512 x 2 bytes = 3 KB de RAM. Se guarda crudo; la conversión a g se hace al imprimir. */
static int16_t           capture_x[MPU6050_CAPTURE_LEN];
static int16_t           capture_y[MPU6050_CAPTURE_LEN];
static int16_t           capture_z[MPU6050_CAPTURE_LEN];
static volatile uint16_t capture_index = 0U;   /* siguiente posición a llenar = cuántas hay llenas */
static volatile bool     capture_on = false;   /* true mientras se llenan los arreglos */

#define RECOVER_PERIOD_MS   500U         /* si el muestreo se cae, se intenta recuperar cada 500 ms */

static volatile bool     bus_fault = false;    /* la ISR encontró I2C1 ocupado: el bus quedó colgado */
static uint32_t          stream_start_tick = 0U;  /* HAL_GetTick() cuando arrancó el muestreo */
static uint32_t          count_recoveries = 0U;   /* veces que mpu6050_poll() reinició el bus */
static uint8_t           busy_strikes = 0U;       /* pulsos INT seguidos que encontraron el bus ocupado */
#define BUSY_STRIKES_MAX    3U   /* 3 INT seguidos (3 ms) con el bus ocupado = bus colgado de verdad */

static void bus_restart(void);

static void i2c1_bus_setup(void);
static void int_pin_init(void);
static bool stream_pause(void);
static void stream_resume(bool was_on);
static void stream_start(void);
static void on_new_sample(void);

/* ---- Bus I2C1 ------------------------------------------------------------ */

/* Configura relojes, pines y el periférico I2C1 en Fast mode (400 kHz).
   Como el profesor, los pines se configuran aquí mismo y no en HAL_I2C_MspInit(). */
void i2c1_Init(void)
{
    /* 1. Relojes: puerto B (pines) e I2C1 (vive en APB1 = 50 MHz) */
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_I2C1_CLK_ENABLE();

    /* 2 y 3. Desbloquea el bus, configura los pines y el periférico (ver i2c1_bus_setup) */
    i2c1_bus_setup();

    /* 4. Interrupciones de I2C1 para la lectura no bloqueante (HAL_I2C_Mem_Read_IT):
          EV = eventos del protocolo (SB, ADDR, TXE, RXNE, BTF); ER = errores (AF, BERR, ARLO).
          Prioridad 1: más urgente que la UART (2) para no perder muestras. */
    HAL_NVIC_SetPriority(I2C1_EV_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(I2C1_EV_IRQn);
    HAL_NVIC_SetPriority(I2C1_ER_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(I2C1_ER_IRQn);

    /* 5. Contador de ciclos de la CPU (DWT->CYCCNT): cuenta a 100 MHz, sirve para medir
          el tiempo entre flancos con resolución de 10 ns (HAL_GetTick solo tiene 1 ms) */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    /* 6. Pin INT del sensor (PB0) como interrupción externa; queda apagada hasta mpu6050_init() */
    int_pin_init();
}

/* Pines y periférico I2C1, empezando desde cero. La usan i2c1_Init() al arrancar y mpu6050_poll()
   cuando el bus se cuelga. Primero el "bus clear" (i2c_recover.h): si el MPU quedó con SDA en 0
   porque el STM32 se reseteó en medio de una lectura, 9 pulsos de SCL lo liberan. Luego se resetea
   I2C1 por RCC, lo único que borra un bit BUSY pegado. */
static void i2c1_bus_setup(void)
{
    GPIO_InitTypeDef gpio = {0};

    (void)i2c_bus_clear(GPIOB, GPIO_PIN_6, GPIO_PIN_7);
    __HAL_RCC_I2C1_FORCE_RESET();
    __HAL_RCC_I2C1_RELEASE_RESET();
    hi2c1.State = HAL_I2C_STATE_RESET;      /* la HAL vuelve a configurarlo todo */

    /* 2. Pines: PB6 = SCL, PB7 = SDA, función alterna AF4 (I2C1) (datasheet, Table 9).
          Antes usaba PB8/PB9; se movió a PB6/PB7 para dejar PB9 libre como SDA de I2C2 (RTC + OLED)
          y PB8 libre para el PWM del servo (TIM4_CH3).
          Open-drain: el pin solo puede bajar la línea; la sube la resistencia pull-up del GY-521.
          Sin pull interno: el módulo ya trae sus pull-ups de 2.2 kΩ. */
    gpio.Pin       = GPIO_PIN_6 | GPIO_PIN_7;
    gpio.Mode      = GPIO_MODE_AF_OD;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = GPIO_AF4_I2C1;
    HAL_GPIO_Init(GPIOB, &gpio);

    /* 3. Periférico I2C1. Aquí se elige Fast mode: con ClockSpeed > 100 kHz la HAL pone F/S = 1
          en CCR y calcula CCR y TRISE a partir de PCLK1 (50 MHz) -> SCL ≈ 397 kHz. */
    hi2c1.Instance             = I2C1;
    hi2c1.Init.ClockSpeed      = 400000U;
    hi2c1.Init.DutyCycle       = I2C_DUTYCYCLE_2;          /* tiempo en bajo : tiempo en alto = 2 : 1 */
    hi2c1.Init.OwnAddress1     = 0U;                       /* somos maestro: no necesitamos dirección propia */
    hi2c1.Init.AddressingMode  = I2C_ADDRESSINGMODE_7BIT;
    hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    hi2c1.Init.NoStretchMode   = I2C_NOSTRETCH_DISABLE;    /* permitimos que el esclavo estire SCL si lo necesita */
    if (HAL_I2C_Init(&hi2c1) != HAL_OK) {
        Error_Handler();
    }
}

/* Vigilante del muestreo: se llama en cada vuelta de app_loop() y casi siempre retorna enseguida.
   Si el bus se colgó (bus_fault) o dejaron de llegar muestras por más de 100 ms:
     1. Primero un arreglo rápido (~1 ms): desbloquea y reinicia I2C1 y retoma el muestreo.
        El MPU conserva su configuración (no perdió energía), así que no hace falta reconfigurarlo.
     2. Solo si con eso no vuelven las muestras, cada 500 ms: además reconfigura el MPU
        (mpu6050_init, que tarda ~100 ms por el reset del sensor). También si el sensor no
        respondió al encender.
   Así un pulso de ruido en el bus se corrige en ~1 ms y la pantalla casi no lo nota. */
void mpu6050_poll(void)
{
    static uint32_t last_full_try = 0U;
    static bool     quick_pending = false;     /* true: ya se hizo el arreglo rápido y no ha funcionado */
    static uint32_t total_at_quick = 0U;       /* count_total cuando se hizo el arreglo rápido */
    uint32_t now = HAL_GetTick();
    bool stalled = false;

    if (mpu_ready && stream_on) {
        uint32_t since = (count_total > 0U) ? latest_tick : stream_start_tick;
        if (((int32_t)(since - stream_start_tick)) < 0) {
            since = stream_start_tick;                  /* la última muestra es de antes del arranque */
        }
        stalled = (now - since) > LATEST_MAX_AGE_MS;
    }
    if (quick_pending && (count_total > (total_at_quick + 10U))) {
        quick_pending = false;                          /* el arreglo rápido funcionó: llegan muestras */
    }
    if (!bus_fault && !stalled && mpu_ready) {
        return;                                         /* todo bien: lo normal */
    }

    if (mpu_ready && !quick_pending) {                  /* 1. arreglo rápido */
        bus_restart();
        count_recoveries++;
        quick_pending = true;
        total_at_quick = count_total;
        stream_start();
        return;
    }
    if ((now - last_full_try) < RECOVER_PERIOD_MS) {
        return;
    }
    last_full_try = now;                                /* 2. arreglo completo */
    bus_restart();
    count_recoveries++;
    quick_pending = false;
    (void)mpu6050_init();                               /* si responde, el muestreo arranca de nuevo */
}

/* Detiene el muestreo, desbloquea el bus y reinicia I2C1 (bus clear + reset por RCC). */
static void bus_restart(void)
{
    (void)stream_pause();
    HAL_NVIC_DisableIRQ(I2C1_EV_IRQn);
    HAL_NVIC_DisableIRQ(I2C1_ER_IRQn);
    i2c1_bus_setup();
    read_busy = false;
    bus_fault = false;
    busy_strikes = 0U;
    HAL_NVIC_EnableIRQ(I2C1_EV_IRQn);
    HAL_NVIC_EnableIRQ(I2C1_ER_IRQn);
}

/* Recorre las direcciones válidas (0x08..0x77) y anota las que responden con ACK.
   Es el "¿hay alguien ahí?" del checkpoint D del profesor. */
uint8_t i2c1_ScanBus(uint8_t *found, uint8_t max_found)
{
    uint8_t count = 0U;
    bool was_on = stream_pause();     /* el bus no puede atender el muestreo y el escaneo a la vez */

    for (uint8_t addr = 0x08U; addr <= 0x77U; addr++) {
        /* 1 intento por dirección: START + dirección + ¿ACK? + STOP */
        if (HAL_I2C_IsDeviceReady(&hi2c1, (uint16_t)(addr << 1), 1U, I2C_TIMEOUT_MS) == HAL_OK) {
            if (count < max_found) {
                found[count] = addr;
            }
            count++;
        }
    }
    stream_resume(was_on);
    return count;
}

/* ---- MPU-6050 ------------------------------------------------------------ */

/* Lee 1 registro: START, 0xD0, reg, START repetido, 0xD1, dato, NACK, STOP. */
bool mpu6050_read_reg(uint8_t reg, uint8_t *value)
{
    bool was_on = stream_pause();
    bool ok = HAL_I2C_Mem_Read(&hi2c1, MPU6050_ADDR_HAL, reg, I2C_MEMADD_SIZE_8BIT,
                               value, 1U, I2C_TIMEOUT_MS) == HAL_OK;
    stream_resume(was_on);
    return ok;
}

/* Escribe 1 registro: START, 0xD0, reg, dato, STOP. */
bool mpu6050_write_reg(uint8_t reg, uint8_t value)
{
    bool was_on = stream_pause();
    bool ok = HAL_I2C_Mem_Write(&hi2c1, MPU6050_ADDR_HAL, reg, I2C_MEMADD_SIZE_8BIT,
                                &value, 1U, I2C_TIMEOUT_MS) == HAL_OK;
    stream_resume(was_on);
    return ok;
}

/* Deja el sensor muestreando a 1 kHz y avisando por INT.
   Orden: ¿responde? -> WHO_AM_I -> reset -> despertar -> filtro y tasa -> ±2 g -> pin INT -> arrancar.
   Primero se configura todo y al final se habilita INT_ENABLE: así no llegan pulsos a medio configurar. */
bool mpu6050_init(void)
{
    (void)stream_pause();             /* mientras se configura no debe haber lecturas por interrupción */
    mpu_ready = false;

    /* 1. ¿Responde alguien en 0x68? (si no: cableado, VCC o AD0) */
    if (HAL_I2C_IsDeviceReady(&hi2c1, MPU6050_ADDR_HAL, 3U, I2C_TIMEOUT_MS) != HAL_OK) {
        return false;
    }

    /* 2. WHO_AM_I: debe dar 0x68. Se guarda para mostrarlo; algunos clones dan otro valor. */
    if (!mpu6050_read_reg(MPU6050_REG_WHO_AM_I, &mpu_who_am_i)) {
        return false;
    }

    /* 3. Reset de todos los registros (bit DEVICE_RESET = 1) y esperar 100 ms */
    if (!mpu6050_write_reg(MPU6050_REG_PWR_MGMT_1, 0x80U)) {
        return false;
    }
    HAL_Delay(100U);

    /* 4. Despertar: SLEEP = 0 y CLKSEL = 1 (reloj del giroscopio X, más estable que el interno).
          Después del reset el chip queda dormido (PWR_MGMT_1 = 0x40) y los datos no cambian. */
    if (!mpu6050_write_reg(MPU6050_REG_PWR_MGMT_1, 0x01U)) {
        return false;
    }

    /* 5. Filtro digital (DLPF_CFG = 1, acelerómetro ~184 Hz). Con el DLPF activo el reloj
          interno de muestreo es 1 kHz (con DLPF_CFG = 0 sería 8 kHz para el giroscopio). */
    if (!mpu6050_write_reg(MPU6050_REG_CONFIG, 0x01U)) {
        return false;
    }

    /* 6. Tasa de muestreo = 1 kHz / (1 + SMPLRT_DIV) = 1 kHz / (1 + 0) = 1000 muestras/s */
    if (!mpu6050_write_reg(MPU6050_REG_SMPLRT_DIV, 0x00U)) {
        return false;
    }

    /* 7. Rango ±2 g (AFS_SEL = 0): 16384 cuentas por g */
    if (!mpu6050_write_reg(MPU6050_REG_ACCEL_CONFIG, 0x00U)) {
        return false;
    }

    /* 8. Pin INT: activo en alto, push-pull, pulso de 50 µs (LATCH_INT_EN = 0).
          Con pulso no hace falta leer INT_STATUS para "bajar" el pin: cae solo. */
    if (!mpu6050_write_reg(MPU6050_REG_INT_PIN_CFG, 0x00U)) {
        return false;
    }

    /* 9. Qué evento activa INT: solo DATA_RDY_EN (bit 0) = "hay una muestra nueva" */
    if (!mpu6050_write_reg(MPU6050_REG_INT_ENABLE, 0x01U)) {
        return false;
    }

    mpu_ready = true;
    stream_start();                   /* desde aquí cada pulso INT produce una lectura */
    return true;
}

bool mpu6050_is_ready(void)
{
    return mpu_ready;
}

uint8_t mpu6050_get_who_am_i(void)
{
    return mpu_who_am_i;
}

/* Lee los 6 bytes 0x3B..0x40 en una sola ráfaga (el MPU avanza solo de registro).
   Orden en el bus: XH, XL, YH, YL, ZH, ZL (big-endian: primero el byte alto). */
bool mpu6050_read_accel(mpu6050_accel_t *accel)
{
    uint8_t raw[6];
    bool was_on = stream_pause();
    bool ok = HAL_I2C_Mem_Read(&hi2c1, MPU6050_ADDR_HAL, MPU6050_REG_ACCEL_XOUT_H,
                               I2C_MEMADD_SIZE_8BIT, raw, sizeof raw, I2C_TIMEOUT_MS) == HAL_OK;

    stream_resume(was_on);
    if (!ok) {
        return false;
    }
    /* Une alto y bajo; el cast a int16_t interpreta el bit 15 como signo (complemento a dos) */
    accel->x = (int16_t)(((uint16_t)raw[0] << 8) | raw[1]);
    accel->y = (int16_t)(((uint16_t)raw[2] << 8) | raw[3]);
    accel->z = (int16_t)(((uint16_t)raw[4] << 8) | raw[5]);
    return true;
}

/* Convierte cuentas a mili-g con enteros: 16384 cuentas = 1000 mg (rango ±2 g). */
int32_t mpu6050_raw_to_mg(int16_t raw)
{
    return ((int32_t)raw * 1000) / MPU6050_ACCEL_LSB_PER_G;
}

/* ---- Muestreo continuo (punto 6A): lado de app_loop() --------------------- */

/* Copia la última muestra. Se apagan las interrupciones un instante para copiar x, y, z juntas:
   si la ISR escribiera a mitad de la copia, podríamos mezclar x de una muestra con z de otra. */
bool mpu6050_get_latest(mpu6050_accel_t *accel)
{
    uint32_t tick;

    __disable_irq();
    accel->x = latest.x;
    accel->y = latest.y;
    accel->z = latest.z;
    tick = latest_tick;
    __enable_irq();
    return (count_total > 0U) && ((HAL_GetTick() - tick) < LATEST_MAX_AGE_MS);
}

void mpu6050_get_stats(mpu6050_stats_t *stats)
{
    stats->rate_hz    = ((HAL_GetTick() - latest_tick) < LATEST_MAX_AGE_MS) ? rate_hz : 0U;
    stats->total      = count_total;
    stats->lost       = count_lost;
    stats->noise      = count_noise;
    stats->i2c_errors = count_errors;
    stats->recoveries = count_recoveries;
}

/* ---- Captura (punto 6B) ---------------------------------------------------- */

/* Pone el índice en 0 y activa el guardado: la ISR llenará las 512 posiciones (512 ms)
   y apagará capture_on sola al llegar al final. Falla si las muestras no están llegando. */
bool mpu6050_capture_start(void)
{
    mpu6050_accel_t dummy;

    if (!mpu6050_get_latest(&dummy)) {
        return false;
    }
    __disable_irq();
    capture_index = 0U;
    capture_on = true;
    __enable_irq();
    return true;
}

bool mpu6050_capture_busy(void)
{
    return capture_on;
}

uint16_t mpu6050_capture_count(void)
{
    return capture_index;
}

/* Lee una posición ya capturada. Solo tiene sentido con la captura terminada. */
bool mpu6050_capture_get(uint16_t index, mpu6050_accel_t *accel)
{
    if (capture_on || (index >= capture_index)) {
        return false;
    }
    accel->x = capture_x[index];
    accel->y = capture_y[index];
    accel->z = capture_z[index];
    return true;
}

/* ---- Pausa y arranque del muestreo ----------------------------------------- */

/* Configura PB0 como entrada con interrupción en flanco de subida (el pulso INT es activo en alto).
   La HAL enciende el reloj de SYSCFG y conecta la línea EXTI0 al puerto B (SYSCFG_EXTICR1).
   (Antes estaba en PB5/D4; se movió a PB0/A3, que es más fácil de ubicar en el header.) */
static void int_pin_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    gpio.Pin  = INT_PIN;
    gpio.Mode = GPIO_MODE_IT_RISING;
    gpio.Pull = GPIO_PULLDOWN;               /* el MPU lo maneja en push-pull; el pull-down lo mantiene
                                                en 0 si el cable queda suelto o flotando */
    HAL_GPIO_Init(INT_PORT, &gpio);
    HAL_NVIC_SetPriority(EXTI0_IRQn, 1, 0);    /* la línea 0 tiene su propio vector */
    /* no se habilita aquí: stream_start() lo hace cuando el sensor ya está configurado */
}

/* Detiene el muestreo y espera (máx. 2 ms) a que termine la lectura en curso, para que el bus
   quede libre para una transacción bloqueante. Devuelve si estaba corriendo, para reanudarlo. */
static bool stream_pause(void)
{
    bool was_on = stream_on;
    uint32_t start = HAL_GetTick();

    HAL_NVIC_DisableIRQ(EXTI0_IRQn);
    stream_on = false;
    while (read_busy && ((HAL_GetTick() - start) < 2U)) {
        /* la lectura por interrupción dura ~0.25 ms: solo hay que esperarla */
    }
    return was_on;
}

static void stream_resume(bool was_on)
{
    if (was_on) {
        stream_start();
    }
}

/* Arranca el muestreo: limpia un pulso viejo que haya quedado pendiente y habilita la EXTI0. */
static void stream_start(void)
{
    read_busy = false;
    stream_start_tick = HAL_GetTick();
    rate_window_start = stream_start_tick;
    rate_window_count = 0U;
    __HAL_GPIO_EXTI_CLEAR_IT(INT_PIN);      /* escribe 1 en EXTI_PR bit 0 */
    stream_on = true;
    HAL_NVIC_EnableIRQ(EXTI0_IRQn);
}

/* ---- Lado de las interrupciones --------------------------------------------- */

/* EXTI0: vector propio de la línea 0 (PB0). Igual se revisa y se limpia el bit 0 de EXTI_PR.
   El nombre tiene que ser idéntico al de startup_stm32f411xx.S: si no, cae en Default_Handler. */
void EXTI0_IRQHandler(void)
{
    if (__HAL_GPIO_EXTI_GET_IT(INT_PIN) != 0U) {
        __HAL_GPIO_EXTI_CLEAR_IT(INT_PIN);  /* bajar la bandera; si no, la ISR se repite sin fin */
        uint32_t now = DWT->CYCCNT;
        if (!stream_on) {
            return;
        }
        if ((now - last_edge_cycles) < MIN_EDGE_CYCLES) {  /* demasiado pronto: ruido, se ignora */
            count_noise++;
            return;
        }
        last_edge_cycles = now;
        if (read_busy) {                     /* la lectura anterior no ha terminado: se pierde esta */
            count_lost++;
            return;
        }
        /* ¿El bus está libre? Si I2C1 tiene BUSY pegado (bus colgado), HAL_I2C_Mem_Read_IT se
           quedaría hasta 25 ms esperando DENTRO de esta interrupción, y como llega otra cada 1 ms,
           la CPU no saldría nunca de aquí: se congela todo, incluido el blinky (prioridad 3).
           En vez de eso se apaga el muestreo y mpu6050_poll() repara el bus desde app_loop(). */
        if ((hi2c1.State != HAL_I2C_STATE_READY) || (__HAL_I2C_GET_FLAG(&hi2c1, I2C_FLAG_BUSY) != RESET)) {
            count_errors++;
            busy_strikes++;
            if (busy_strikes >= BUSY_STRIKES_MAX) {   /* ocupado 3 veces seguidas: está colgado */
                bus_fault = true;
                stream_on = false;
                HAL_NVIC_DisableIRQ(EXTI0_IRQn);
            }
            return;                                 /* una sola vez puede ser un pulso suelto: se salta */
        }
        busy_strikes = 0U;
        read_busy = true;
        /* Arranca la lectura y retorna de inmediato: la HAL la avanza en I2C1_EV_IRQHandler */
        if (HAL_I2C_Mem_Read_IT(&hi2c1, MPU6050_ADDR_HAL, MPU6050_REG_ACCEL_XOUT_H,
                                I2C_MEMADD_SIZE_8BIT, rx_buf, sizeof rx_buf) != HAL_OK) {
            read_busy = false;
            count_errors++;
        }
    }
}

/* Eventos de I2C1 (SB, ADDR, RXNE, BTF...): cada byte de la lectura pasa por aquí */
void I2C1_EV_IRQHandler(void)
{
    HAL_I2C_EV_IRQHandler(&hi2c1);
}

/* Errores de I2C1 (NACK, error de bus, arbitraje perdido) */
void I2C1_ER_IRQHandler(void)
{
    HAL_I2C_ER_IRQHandler(&hi2c1);
}

/* La HAL la llama cuando llegaron los 6 bytes. Sobrescribe la función __weak de la HAL.
   El OLED (I2C2 por DMA) no necesita callback: oled_poll() pregunta si el bus quedó libre.
   Por eso aquí y en HAL_I2C_ErrorCallback solo se atiende I2C1. */
void HAL_I2C_MemRxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C1) {
        on_new_sample();
        read_busy = false;
    }
}

void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C1) {
        count_errors++;
        read_busy = false;
    }
}

/* Corre dentro de la interrupción: arma la muestra, la publica como "última",
   la guarda en los arreglos si hay captura activa y cuenta la tasa por segundo. */
static void on_new_sample(void)
{
    int16_t x = (int16_t)(((uint16_t)rx_buf[0] << 8) | rx_buf[1]);
    int16_t y = (int16_t)(((uint16_t)rx_buf[2] << 8) | rx_buf[3]);
    int16_t z = (int16_t)(((uint16_t)rx_buf[4] << 8) | rx_buf[5]);
    uint32_t now = HAL_GetTick();

    latest.x = x;
    latest.y = y;
    latest.z = z;
    latest_tick = now;
    count_total++;

    if (capture_on) {
        uint16_t i = capture_index;
        capture_x[i] = x;
        capture_y[i] = y;
        capture_z[i] = z;
        i++;
        capture_index = i;
        if (i >= MPU6050_CAPTURE_LEN) {
            capture_on = false;              /* arreglos llenos: la captura se detiene sola */
        }
    }

    rate_window_count++;
    if ((now - rate_window_start) >= 1000U) {  /* cada segundo guarda cuántas muestras hubo */
        rate_hz = rate_window_count;
        rate_window_count = 0U;
        rate_window_start = now;
    }
}

/* Core/common/ds1307.c — Bus I2C2 (compartido por el DS1307 y el OLED) y reloj DS1307 (punto 4)
 *
 * Mismo estilo que mpu6050.c: cada función del DS1307 hace una transacción I2C bloqueante y devuelve
 * false si el chip no contesta, para que el comando muestre el error por UART.
 *
 * El bus I2C2 lo comparten dos chips: el DS1307 (0x68) y el OLED SSD1306 (0x3C, punto 8).
 * El OLED envía su imagen por DMA (DMA1 Stream 7, canal 7 = I2C2_TX), por pedazos de 128 bytes.
 * Regla para compartir: antes de cualquier transacción bloqueante se espera a que termine el
 * pedazo del OLED que esté en curso (i2c2_wait_free). Como el OLED solo arranca pedazos nuevos
 * desde app_loop(), nunca hay dos transacciones a la vez.
 *
 * Idea clave del DS1307: la hora vive en 7 registros (0x00..0x06) guardados en BCD.
 * BCD = cada dígito decimal en 4 bits: 45 segundos se guarda como 0x45 (0100 0101), no como 0x2D.
 * Por eso al leer se convierte BCD -> binario y al escribir binario -> BCD.
 */
#include "stm32f4xx_hal.h"
#include "system.h"
#include "ds1307.h"
#include "i2c_recover.h"

#define I2C_TIMEOUT_MS     10U                          /* espera máxima por transacción */
#define DS1307_ADDR_HAL    (DS1307_ADDR_7BIT << 1)      /* la HAL pide la dirección corrida 1 bit: 0x68 -> 0xD0 */

#define DS1307_CH_BIT      0x80U   /* registro 0x00, bit 7: Clock Halt (1 = oscilador detenido) */
#define DS1307_12H_BIT     0x40U   /* registro 0x02, bit 6: 1 = modo 12 h, 0 = modo 24 h */

#define I2C2_WAIT_FREE_MS  20U    /* un pedazo del OLED (130 bytes a 100 kHz) dura ~12 ms */

static I2C_HandleTypeDef hi2c2;          /* manejador de I2C2 (lo usan el DS1307 y el OLED) */
static DMA_HandleTypeDef hdma_i2c2_tx;   /* DMA1 Stream 7, canal 7: I2C2_TX (RM0383, Table 27) */

static uint8_t bcd_to_bin(uint8_t bcd);
static uint8_t bin_to_bcd(uint8_t bin);
static bool    ds1307_read_regs(uint8_t reg, uint8_t *data, uint16_t len);
static bool    ds1307_write_regs(uint8_t reg, uint8_t *data, uint16_t len);
static void    i2c2_bus_setup(void);
static uint32_t i2c2_recoveries = 0U;    /* veces que se desbloqueó y reinició I2C2 */

/* ---- Bus I2C2 ------------------------------------------------------------ */

/* Configura relojes, pines, el periférico I2C2 en Standard mode (100 kHz) y su DMA de transmisión. */
void i2c2_Init(void)
{
    /* 1. Relojes: puerto B (pines) e I2C2 (vive en APB1 = 50 MHz) */
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_I2C2_CLK_ENABLE();

    /* 2 a 4. Bus clear, pines, periférico y DMA (ver i2c2_bus_setup) */
    i2c2_bus_setup();

    /* 5. Interrupciones. Con DMA la HAL igual necesita las de I2C2: al terminar el DMA espera
          el evento BTF (último byte enviado) para generar el STOP. Prioridad 3: la más baja,
          el OLED puede esperar; el MPU (1) y la UART (2) no. */
    HAL_NVIC_SetPriority(DMA1_Stream7_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream7_IRQn);
    HAL_NVIC_SetPriority(I2C2_EV_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(I2C2_EV_IRQn);
    HAL_NVIC_SetPriority(I2C2_ER_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(I2C2_ER_IRQn);
}

/* Desbloquea y reinicia I2C2 y su DMA. La llaman i2c2_wait_free() y el OLED cuando una
   transferencia no termina o el bit BUSY quedó pegado (cable flojo, reset a mitad de un byte). */
void i2c2_recover(void)
{
    HAL_NVIC_DisableIRQ(I2C2_EV_IRQn);
    HAL_NVIC_DisableIRQ(I2C2_ER_IRQn);
    HAL_NVIC_DisableIRQ(DMA1_Stream7_IRQn);
    i2c2_bus_setup();                          /* HAL_DMA_Init también detiene un DMA a medias */
    i2c2_recoveries++;
    HAL_NVIC_EnableIRQ(DMA1_Stream7_IRQn);
    HAL_NVIC_EnableIRQ(I2C2_EV_IRQn);
    HAL_NVIC_EnableIRQ(I2C2_ER_IRQn);
}

uint32_t i2c2_recovery_count(void)
{
    return i2c2_recoveries;
}

/* Pines, periférico y DMA de I2C2 desde cero. Primero el "bus clear" (i2c_recover.h) y el reset
   de I2C2 por RCC: si un esclavo quedó con SDA en 0 o el bit BUSY quedó pegado, esto lo libera. */
static void i2c2_bus_setup(void)
{
    GPIO_InitTypeDef gpio = {0};

    (void)i2c_bus_clear(GPIOB, GPIO_PIN_10, GPIO_PIN_9);
    __HAL_RCC_I2C2_FORCE_RESET();
    __HAL_RCC_I2C2_RELEASE_RESET();
    hi2c2.State = HAL_I2C_STATE_RESET;          /* la HAL vuelve a configurarlo todo */

    /* 2. Pines (datasheet, Table 9): PB10 = I2C2_SCL con AF4, PB9 = I2C2_SDA con AF9.
          Ojo: cada pin lleva un AF distinto, por eso se configuran por separado.
          Open-drain y sin pull interno: las pull-ups son dos resistencias de 4.7 kΩ en la breadboard,
          de PB10 a 3V3 y de PB9 a 3V3 (las del módulo Tiny RTC se quitaron para que el bus no suba
          a 5 V). El pin solo baja la línea; la resistencia es la que la sube. */
    gpio.Mode      = GPIO_MODE_AF_OD;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_HIGH;

    gpio.Pin       = GPIO_PIN_10;
    gpio.Alternate = GPIO_AF4_I2C2;
    HAL_GPIO_Init(GPIOB, &gpio);

    gpio.Pin       = GPIO_PIN_9;
    gpio.Alternate = GPIO_AF9_I2C2;
    HAL_GPIO_Init(GPIOB, &gpio);

    /* 3. Periférico I2C2. Con ClockSpeed = 100 kHz la HAL deja F/S = 0 (Standard mode) y calcula
          (RM0383 §18.6.8 p. 502 y §18.6.9 p. 503), con PCLK1 = 50 MHz (periodo 20 ns):
            CCR   = PCLK1 / (2 x 100 kHz) = 250     -> SCL 5 us en bajo + 5 us en alto = 10 us
            TRISE = 1000 ns / 20 ns + 1   = 51      -> tiempo máximo de subida en Standard mode: 1000 ns */
    hi2c2.Instance             = I2C2;
    hi2c2.Init.ClockSpeed      = 100000U;                  /* el DS1307 no admite más de 100 kHz */
    hi2c2.Init.DutyCycle       = I2C_DUTYCYCLE_2;          /* solo importa en Fast mode; aquí se ignora */
    hi2c2.Init.OwnAddress1     = 0U;                       /* somos maestro */
    hi2c2.Init.AddressingMode  = I2C_ADDRESSINGMODE_7BIT;
    hi2c2.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    hi2c2.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    hi2c2.Init.NoStretchMode   = I2C_NOSTRETCH_DISABLE;
    if (HAL_I2C_Init(&hi2c2) != HAL_OK) {
        Error_Handler();
    }

    /* 4. DMA para transmitir (lo usa el OLED): RAM -> registro DR de I2C2, byte por byte.
          DMA1 Stream 7 con canal 7 es la única petición de I2C2_TX (RM0383, Table 27).
          No choca con la UART: USART2 usa los streams 5 y 6 del mismo DMA1. */
    __HAL_RCC_DMA1_CLK_ENABLE();
    hdma_i2c2_tx.Instance                 = DMA1_Stream7;
    hdma_i2c2_tx.Init.Channel             = DMA_CHANNEL_7;
    hdma_i2c2_tx.Init.Direction           = DMA_MEMORY_TO_PERIPH;
    hdma_i2c2_tx.Init.PeriphInc           = DMA_PINC_DISABLE;      /* siempre el mismo registro DR */
    hdma_i2c2_tx.Init.MemInc              = DMA_MINC_ENABLE;       /* avanza por el buffer de la imagen */
    hdma_i2c2_tx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_i2c2_tx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
    hdma_i2c2_tx.Init.Mode                = DMA_NORMAL;            /* envía N bytes y se detiene */
    hdma_i2c2_tx.Init.Priority            = DMA_PRIORITY_LOW;
    hdma_i2c2_tx.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_i2c2_tx) != HAL_OK) {
        Error_Handler();
    }
    __HAL_LINKDMA(&hi2c2, hdmatx, hdma_i2c2_tx);   /* la HAL encuentra el DMA por hi2c2.hdmatx */
}

/* true mientras hay una transferencia por DMA en curso (un pedazo de la imagen del OLED). */
bool i2c2_is_busy(void)
{
    return HAL_I2C_GetState(&hi2c2) != HAL_I2C_STATE_READY;
}

/* Espera (máx. timeout_ms) a que termine la transferencia por DMA en curso.
   Todas las funciones bloqueantes de este archivo la llaman antes de usar el bus.
   Si la transferencia no termina, o el bus quedó con BUSY pegado, lo desbloquea (i2c2_recover):
   esta transacción falla, pero la siguiente ya encuentra el bus sano. */
bool i2c2_wait_free(uint32_t timeout_ms)
{
    uint32_t start = HAL_GetTick();

    while (i2c2_is_busy()) {
        if ((HAL_GetTick() - start) >= timeout_ms) {
            i2c2_recover();                         /* el DMA se quedó colgado */
            return false;
        }
    }
    start = HAL_GetTick();
    while (__HAL_I2C_GET_FLAG(&hi2c2, I2C_FLAG_BUSY) != RESET) {   /* el STOP tarda unos µs en verse */
        if ((HAL_GetTick() - start) >= 2U) {
            i2c2_recover();                         /* BUSY pegado: bus colgado */
            return false;
        }
    }
    return true;
}

/* ¿Responde 'addr7' con ACK? (1 intento) */
bool i2c2_is_device_ready(uint8_t addr7)
{
    if (!i2c2_wait_free(I2C2_WAIT_FREE_MS)) {
        return false;
    }
    return HAL_I2C_IsDeviceReady(&hi2c2, (uint16_t)(addr7 << 1), 2U, I2C_TIMEOUT_MS) == HAL_OK;
}

/* Escritura bloqueante: START, dirección, 'reg', datos..., STOP. El OLED la usa en su configuración
   inicial; ahí 'reg' es el byte de control (0x00 = comandos, 0x40 = datos de imagen). */
bool i2c2_mem_write(uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len)
{
    if (!i2c2_wait_free(I2C2_WAIT_FREE_MS)) {
        return false;
    }
    return HAL_I2C_Mem_Write(&hi2c2, (uint16_t)(addr7 << 1), reg, I2C_MEMADD_SIZE_8BIT,
                             (uint8_t *)data, len, I2C_TIMEOUT_MS) == HAL_OK;
}

/* Escritura por DMA, NO bloqueante: la HAL envía START, dirección y 'reg' (~0.3 ms) y deja que
   el DMA envíe los datos; retorna enseguida. Devuelve false si el bus está ocupado o nadie
   contestó. 'data' debe seguir existiendo hasta que i2c2_is_busy() vuelva a ser false. */
bool i2c2_mem_write_dma(uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len)
{
    if (i2c2_is_busy()) {
        return false;
    }
    return HAL_I2C_Mem_Write_DMA(&hi2c2, (uint16_t)(addr7 << 1), reg, I2C_MEMADD_SIZE_8BIT,
                                 (uint8_t *)data, len) == HAL_OK;
}

/* ---- Interrupciones de I2C2 y de su DMA (solo las usa la transmisión por DMA del OLED) ---- */

/* DMA1 Stream 7: "terminé de entregar los bytes" (TC) o error del DMA */
void DMA1_Stream7_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_i2c2_tx);
}

/* Eventos de I2C2: después del DMA llega BTF y la HAL genera el STOP y deja el estado en READY */
void I2C2_EV_IRQHandler(void)
{
    HAL_I2C_EV_IRQHandler(&hi2c2);
}

/* Errores de I2C2 (NACK, error de bus): la HAL aborta y deja el estado en READY */
void I2C2_ER_IRQHandler(void)
{
    HAL_I2C_ER_IRQHandler(&hi2c2);
}

/* Igual que i2c1_ScanBus(), pero en I2C2. Deben aparecer 0x3C (OLED), 0x50 (EEPROM del Tiny RTC) y 0x68 (DS1307). */
uint8_t i2c2_ScanBus(uint8_t *found, uint8_t max_found)
{
    uint8_t count = 0U;

    if (!i2c2_wait_free(I2C2_WAIT_FREE_MS)) {    /* deja terminar el pedazo del OLED en curso */
        return 0U;
    }

    for (uint8_t addr = 0x08U; addr <= 0x77U; addr++) {
        if (HAL_I2C_IsDeviceReady(&hi2c2, (uint16_t)(addr << 1), 1U, I2C_TIMEOUT_MS) == HAL_OK) {
            if (count < max_found) {
                found[count] = addr;
            }
            count++;
        }
    }
    return count;
}

/* ---- DS1307 -------------------------------------------------------------- */

bool ds1307_is_present(void)
{
    if (!i2c2_wait_free(I2C2_WAIT_FREE_MS)) {
        return false;
    }
    return HAL_I2C_IsDeviceReady(&hi2c2, DS1307_ADDR_HAL, 3U, I2C_TIMEOUT_MS) == HAL_OK;
}

/* Lee solo el registro de segundos y mira el bit CH. De fábrica (o si se perdió la batería) CH = 1. */
bool ds1307_is_running(void)
{
    uint8_t sec;

    if (!ds1307_read_regs(DS1307_REG_SECONDS, &sec, 1U)) {
        return false;
    }
    return (sec & DS1307_CH_BIT) == 0U;
}

/* Lee los 7 registros de hora y fecha en una sola ráfaga (el puntero interno avanza solo).
   Al recibir el START el DS1307 copia la hora a un buffer: así nunca se mezcla un minuto viejo
   con un segundo nuevo, aunque el reloj cambie en medio de la lectura. */
bool ds1307_read(ds1307_time_t *t)
{
    uint8_t raw[7];

    if (!ds1307_read_regs(DS1307_REG_SECONDS, raw, sizeof raw)) {
        return false;
    }
    t->running     = (raw[0] & DS1307_CH_BIT) == 0U;
    t->seconds     = bcd_to_bin(raw[0] & 0x7FU);       /* quita el bit CH antes de convertir */
    t->minutes     = bcd_to_bin(raw[1] & 0x7FU);
    t->hours       = bcd_to_bin(raw[2] & 0x3FU);       /* bits 5:0 en modo 24 h */
    t->day_of_week = raw[3] & 0x07U;                   /* 1..7, un solo dígito: BCD = binario */
    t->date        = bcd_to_bin(raw[4] & 0x3FU);
    t->month       = bcd_to_bin(raw[5] & 0x1FU);
    t->year        = bcd_to_bin(raw[6]);
    return true;
}

/* Escribe 0x00..0x02 en una ráfaga. CH = 0 arranca el oscilador; bit 6 de horas = 0 elige 24 h.
   Los rangos los valida el comando antes de llamar aquí. */
bool ds1307_set_time(uint8_t hours, uint8_t minutes, uint8_t seconds)
{
    uint8_t raw[3];

    raw[0] = bin_to_bcd(seconds) & (uint8_t)~DS1307_CH_BIT;   /* CH = 0: el reloj corre */
    raw[1] = bin_to_bcd(minutes);
    raw[2] = bin_to_bcd(hours) & (uint8_t)~DS1307_12H_BIT;    /* modo 24 h */
    return ds1307_write_regs(DS1307_REG_SECONDS, raw, sizeof raw);
}

/* Escribe 0x03..0x06 en una ráfaga: día de la semana, día del mes, mes y año. */
bool ds1307_set_date(uint8_t date, uint8_t month, uint8_t year, uint8_t day_of_week)
{
    uint8_t raw[4];

    raw[0] = day_of_week;          /* 1..7: un dígito, BCD y binario coinciden */
    raw[1] = bin_to_bcd(date);
    raw[2] = bin_to_bcd(month);
    raw[3] = bin_to_bcd(year);
    return ds1307_write_regs(DS1307_REG_DAY, raw, sizeof raw);
}

/* ---- Funciones auxiliares ------------------------------------------------ */

/* 0x45 -> 45: decenas en el nibble alto, unidades en el bajo */
static uint8_t bcd_to_bin(uint8_t bcd)
{
    return (uint8_t)(((bcd >> 4) * 10U) + (bcd & 0x0FU));
}

/* 45 -> 0x45 */
static uint8_t bin_to_bcd(uint8_t bin)
{
    return (uint8_t)(((bin / 10U) << 4) | (bin % 10U));
}

/* Lectura de 'len' registros desde 'reg': START, 0xD0, reg, START repetido, 0xD1, datos..., NACK, STOP. */
static bool ds1307_read_regs(uint8_t reg, uint8_t *data, uint16_t len)
{
    if (!i2c2_wait_free(I2C2_WAIT_FREE_MS)) {    /* el OLED podría estar enviando un pedazo */
        return false;
    }
    return HAL_I2C_Mem_Read(&hi2c2, DS1307_ADDR_HAL, reg, I2C_MEMADD_SIZE_8BIT,
                            data, len, I2C_TIMEOUT_MS) == HAL_OK;
}

/* Escritura de 'len' registros desde 'reg': START, 0xD0, reg, datos..., STOP. */
static bool ds1307_write_regs(uint8_t reg, uint8_t *data, uint16_t len)
{
    if (!i2c2_wait_free(I2C2_WAIT_FREE_MS)) {
        return false;
    }
    return HAL_I2C_Mem_Write(&hi2c2, DS1307_ADDR_HAL, reg, I2C_MEMADD_SIZE_8BIT,
                             data, len, I2C_TIMEOUT_MS) == HAL_OK;
}

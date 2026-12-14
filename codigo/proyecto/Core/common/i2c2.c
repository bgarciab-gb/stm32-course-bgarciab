/* Core/common/i2c2.c — Bus I2C2 en PB10 (SCL) y PB9 (SDA) a 400 kHz (I2C2_SPEED_HZ), con DMA para el OLED
 *
 * Este código estaba antes dentro de ds1307.c (el RTC y el OLED compartían el bus). Para el Breakout
 * el RTC se quitó y el bus quedó solo para el OLED, así que pasó a su propio módulo sin cambios
 * de lógica: mismas funciones, mismas interrupciones, mismas prioridades.
 *
 * El OLED envía su imagen por DMA (DMA1 Stream 7, canal 7 = I2C2_TX), por pedazos de 128 bytes.
 * Regla para usar el bus: antes de cualquier transacción bloqueante se espera a que termine el
 * pedazo del OLED que esté en curso (i2c2_wait_free). Como el OLED solo arranca pedazos nuevos
 * desde app_loop(), nunca hay dos transacciones a la vez.
 */
#include "stm32f4xx_hal.h"
#include "system.h"
#include "i2c2.h"
#include "i2c_recover.h"

#define I2C_TIMEOUT_MS     10U    /* espera máxima por transacción */
#define I2C2_WAIT_FREE_MS  20U    /* un pedazo del OLED (130 bytes) dura ~12 ms a 100 kHz, ~3 ms a 400 kHz */

static I2C_HandleTypeDef hi2c2;          /* manejador de I2C2 (lo usa el OLED) */
static DMA_HandleTypeDef hdma_i2c2_tx;   /* DMA1 Stream 7, canal 7: I2C2_TX (RM0383, Table 27) */
static uint32_t i2c2_recoveries = 0U;    /* veces que se desbloqueó y reinició I2C2 */

static void    i2c2_bus_setup(void);


/* Configura relojes, pines, el periférico I2C2 a I2C2_SPEED_HZ y su DMA de transmisión. */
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
          de PB10 a 3V3 y de PB9 a 3V3 (el OLED trae además las suyas de ~10 kΩ; en paralelo dan ~3.5 kΩ).
          El pin solo baja la línea; la resistencia es la que la sube. */
    gpio.Mode      = GPIO_MODE_AF_OD;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_HIGH;

    gpio.Pin       = GPIO_PIN_10;
    gpio.Alternate = GPIO_AF4_I2C2;
    HAL_GPIO_Init(GPIOB, &gpio);

    gpio.Pin       = GPIO_PIN_9;
    gpio.Alternate = GPIO_AF9_I2C2;
    HAL_GPIO_Init(GPIOB, &gpio);

    /* 3. Periférico I2C2 (RM0383 §18.6.8 p. 502 y §18.6.9 p. 503), con PCLK1 = 50 MHz (periodo 20 ns).
          La HAL elige el modo según ClockSpeed:
          - 100 kHz -> F/S = 0 (Standard mode):
            CCR   = PCLK1 / (2 x 100 kHz) = 250     -> SCL 5 us en bajo + 5 us en alto = 10 us
            TRISE = 1000 ns / 20 ns + 1   = 51      -> tiempo máximo de subida en Standard mode: 1000 ns
          - 400 kHz -> F/S = 1 (Fast mode), DUTY = 0 (bajo = 2 x alto):
            CCR   = PCLK1 / (3 x 400 kHz) = 41,7 -> la HAL redondea hacia arriba: 42
                    -> alto 42 x 20 ns = 0,84 us, bajo 1,68 us, periodo 2,52 us = ~397 kHz
            TRISE = 300 ns / 20 ns + 1    = 16      -> tiempo máximo de subida en Fast mode: 300 ns */
    hi2c2.Instance             = I2C2;
    hi2c2.Init.ClockSpeed      = I2C2_SPEED_HZ;            /* 400 kHz (i2c2.h); el examen usaba 100 kHz */
    hi2c2.Init.DutyCycle       = I2C_DUTYCYCLE_2;          /* Fast mode: SCL bajo = 2 x alto (en 100 kHz se ignora) */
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

/* Igual que i2c1_ScanBus(), pero en I2C2. Debe aparecer 0x3C (OLED). */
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

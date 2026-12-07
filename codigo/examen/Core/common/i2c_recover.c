/* Core/common/i2c_recover.c — Bus clear: 9 pulsos en SCL + STOP manual (ver i2c_recover.h) */
#include "i2c_recover.h"

/* ~5 µs a 100 MHz: medio periodo de un reloj de 100 kHz. Es un retardo de CPU (no usa SysTick),
   para que también funcione si se llama con las interrupciones ocupadas. */
static void half_bit_delay(void)
{
    for (volatile uint32_t i = 0U; i < 150U; i++) {
    }
}

bool i2c_bus_clear(GPIO_TypeDef *port, uint16_t scl_pin, uint16_t sda_pin)
{
    GPIO_InitTypeDef gpio = {0};

    /* 1. SCL y SDA como salidas open-drain en 1: el pin "suelta" la línea y la pull-up la sube */
    HAL_GPIO_WritePin(port, scl_pin | sda_pin, GPIO_PIN_SET);
    gpio.Pin   = scl_pin | sda_pin;
    gpio.Mode  = GPIO_MODE_OUTPUT_OD;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(port, &gpio);
    half_bit_delay();

    /* 2. Hasta 9 pulsos de reloj, parando en cuanto el esclavo suelta SDA */
    for (uint8_t i = 0U; (i < 9U) && (HAL_GPIO_ReadPin(port, sda_pin) == GPIO_PIN_RESET); i++) {
        HAL_GPIO_WritePin(port, scl_pin, GPIO_PIN_RESET);
        half_bit_delay();
        HAL_GPIO_WritePin(port, scl_pin, GPIO_PIN_SET);
        half_bit_delay();
    }

    /* 3. STOP manual: con SCL en 1, SDA pasa de 0 a 1 */
    HAL_GPIO_WritePin(port, scl_pin, GPIO_PIN_RESET);
    half_bit_delay();
    HAL_GPIO_WritePin(port, sda_pin, GPIO_PIN_RESET);
    half_bit_delay();
    HAL_GPIO_WritePin(port, scl_pin, GPIO_PIN_SET);
    half_bit_delay();
    HAL_GPIO_WritePin(port, sda_pin, GPIO_PIN_SET);
    half_bit_delay();

    return HAL_GPIO_ReadPin(port, sda_pin) == GPIO_PIN_SET;
}

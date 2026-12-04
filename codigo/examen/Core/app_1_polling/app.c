/* Core/app_1_polling/app.c — Stage 1*/
#include "app.h"
#include "stm32f4xx_hal.h"
#include "stm32f4xx_hal_uart.h"
#include "system.h"
#include "stdio.h"
#include "string.h"

#define TX_TIMEOUT_MS 100U /* Tiempo máximo (en ms) aceptado para esperar por una transmisión*/
#define RX_TIMEOUT_MS 10U /* Tiempo máximo que espera app_loop() para que llegue un byte*/
#define TICK_PERIOD_MS 1000U /* Se imprime un 'tick' cada segundo*/

static UART_HandleTypeDef huart2; 

static void uart2_init(void);
static void uart2_send_text(const char *text);


void app_init(void)
{
    /* Corre una sola vez después del start-up, después de la función de reloj y heartbeat.
    Se configura USART2 e imprime el siguiente texto*/

    uart2_init();
    uart2_send_text("\r\nStage 1: polling. Type something.\r\n");
}

void app_loop(void)
{
    /* Corre siempre porque se llama del main()*/

    static uint32_t last_tick_ms = 0U; // guarda en qué ms se imprimió el último tick
    static uint32_t tick_count = 0U; // Se incrementa aproximadamente cada segundo
    uint8_t byte_aux; // guarda la tecla recibida (1 byte sin signo)
    char msg[40]; // arreglo paraa guardar los caracteres del mensaje

    /* 1. Cada segundo imprime un tick y los ms transcurridos desde que arrancó el programa*/
    if ((HAL_GetTick() - last_tick_ms) >= TICK_PERIOD_MS) {
        last_tick_ms = HAL_GetTick();
        tick_count++;
        (void)snprintf(msg, sizeof msg, "tick %lu at %lu ms\r\n",
                       (unsigned long)tick_count, (unsigned long)last_tick_ms);
        uart2_send_text(msg);
    }

    /* 2. Espera recibir 1 byte en 10 ms (RX_TIMEOUT_MS) si no, no entra al if. */
    if (HAL_UART_Receive(&huart2, &byte_aux, 1U, RX_TIMEOUT_MS) == HAL_OK) {
        // verifica que el caracter ASCII se pueda imprimir, si no, se imprime '.'
        char shown = ((byte_aux >= 0x20U) && (byte_aux < 0x7FU)) ? (char)byte_aux : '.';
        (void)snprintf(msg, sizeof msg, "rx: '%c' 0x%02X\r\n", shown, byte_aux); // se construye el mensaje
        uart2_send_text(msg); // se transmite el mensaje
    }
}

/*
** Se configura USART2 con 115200 baudrate 8N1 en los pines PA2 y PA3
** no se utilizan interrupciones
*/
static void uart2_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    /* 1. Señal de reloj para USART2 (APB1) y GPIOA*/
    __HAL_RCC_USART2_CLK_ENABLE(); 
    __HAL_RCC_GPIOA_CLK_ENABLE();


    /* 2. Pines: PA2 = TX, PA3 = RX, ambos como función alternativa AF7 --> USART2*/
    gpio.Pin= GPIO_PIN_2 | GPIO_PIN_3; // selecciona PA2 y PA3
    gpio.Mode= GPIO_MODE_AF_PP; // Modo función alternativa, salida push-pull
    gpio.Pull= GPIO_PULLUP; // activa R. pull-up, la señal reposa en alto
    gpio.Speed= GPIO_SPEED_FREQ_HIGH; // velocidad alta
    gpio.Alternate = GPIO_AF7_USART2; // selecciona funcion AF7 para los pines
    HAL_GPIO_Init(GPIOA, &gpio); // SE APLICA LA CONFIGURACIÓN PARA MODIFICAR LOS REGISTROS


    /* 3. Config. del periferico: 115200, 8N1, transmisión y recepción, sin flow control */
    huart2.Instance = USART2; // selecciona USART2
    huart2.Init.BaudRate = 115200U; // 115200 bit/s
    huart2.Init.WordLength = UART_WORDLENGTH_8B; // informacion de 8 bits
    huart2.Init.StopBits = UART_STOPBITS_1; // 1 bit de parada
    huart2.Init.Parity = UART_PARITY_NONE ; // sin bit de paridad
    huart2.Init.Mode = UART_MODE_TX_RX; // se habilita transmisión y recepción
    huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE; // no flow control
    huart2.Init.OverSampling = UART_OVERSAMPLING_16; // analiza la señal 16 veces por bit para identificar correctamente si es 0 o 1
    if (HAL_UART_Init(&huart2) != HAL_OK) {Error_Handler(); } // se aplica la configuración verificando que no haya errores en la inicialización

}

   /* 4. NVIC: nada. estamos trabajando en polling*/

/* Envía una string de C y espera hasta que se haya transmitido (es bloqueante)*/
/* se ignora el estado devuelto. No es crítico perder un mensaje de texto en este caso*/
static void uart2_send_text(const char *text){
    (void)HAL_UART_Transmit(&huart2, (const uint8_t *)text,
                        (uint16_t)strlen(text), TX_TIMEOUT_MS); //void indica que se descarta el valor devuelto
}
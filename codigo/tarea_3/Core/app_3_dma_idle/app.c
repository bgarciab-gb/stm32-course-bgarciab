/* Core/app_3_dma_idle/app.c — Stage 3: recepción por DMA terminada al detectar línea IDLE */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "stm32f4xx_hal.h"
#include "app.h"
#include "system.h"

#define TX_TIMEOUT_MS   100U    /* Tiempo máximo (en ms) para esperar la transmisión */
#define RX_DMA_SIZE     32U     /* Tamaño pequeño a propósito: fácil de llenar en los experimentos */

static UART_HandleTypeDef huart2;                 // manejador de USART2
static DMA_HandleTypeDef hdma_usart2_rx;          /* static: la HAL guarda un puntero a esta estructura durante toda la ejecución */
static uint8_t rx_dma_buf[RX_DMA_SIZE];           /* el controlador DMA escribe aquí los bytes recibidos */
static volatile bool rx_event_ready = false;      /* el callback la pone en true al llegar un bloque; app_loop() la limpia */
static volatile uint16_t rx_event_size = 0U;      // cuántos bytes llegaron en el último bloque
static volatile uint32_t rx_event_type = 0U;      // qué evento disparó el callback (IDLE, TC o HT)
static volatile uint32_t rx_error_count = 0U;     // contador de errores de UART/DMA
static volatile uint32_t rx_last_error = 0U;      // código del último error registrado

/* Prototipos de funciones privadas */
static void uart2_init(void);
static void uart2_start_rx(void);
static void uart2_send_text(const char *text);
static void print_block(uint32_t event_type, uint16_t size);
static void event_name(uint32_t event_type, char *name, size_t name_size);

/* Corre una sola vez al arrancar, después del reloj y del heartbeat.
   Configura USART2 y su DMA, imprime el mensaje inicial y arranca la primera recepción. */
void app_init(void)
{
    uart2_init(); // inicializa USART2 (y llama automáticamente a HAL_UART_MspInit para DMA, pines y NVIC)
    uart2_send_text("\r\nStage 3: DMA reception, ended by IDLE.\r\n");
    uart2_start_rx(); // inicia la recepción por DMA hasta detectar IDLE o llenar el buffer
}

/* Corre siempre porque se llama desde main(). Cuando el callback avisa que llegó un bloque,
   toma los datos del evento de forma segura, imprime el bloque y luego reporta cualquier error. */
void app_loop(void)
{
    static uint32_t reported_errors = 0U; // errores ya reportados por pantalla
    char msg[64];                         // arreglo temporal para formatear mensajes de error

    /* 1. Si el callback anunció que hay un bloque listo */
    if (rx_event_ready) {
        uint16_t size_aux; // copia local del tamaño recibido
        uint32_t type_aux; // copia local del tipo de evento

        __disable_irq();                /* sección crítica: deshabilita interrupciones para leer y limpiar sin que un callback interrumpa a medias */
        size_aux = rx_event_size;       // guarda el tamaño del bloque
        type_aux = rx_event_type;       // guarda si terminó por IDLE o TC
        rx_event_ready = false;         // marca el evento como consumido
        __enable_irq();                 // vuelve a habilitar las interrupciones

        print_block(type_aux, size_aux); // imprime el tipo de evento, la cantidad de bytes y el texto recibido
    }

    /* 2. Reporta si ocurrió algún error nuevo en la recepción */
    if (rx_error_count != reported_errors) {
        reported_errors = rx_error_count;
        (void)snprintf(msg, sizeof msg, "\r\n[uart error 0x%02lX, reception restarted]\r\n",
                       (unsigned long)rx_last_error); // arma el mensaje con el código de error
        uart2_send_text(msg); // envía el mensaje por UART
    }
}

/* ---- Lado de las interrupciones ---------------------------------------- */

/* Manejador de interrupción de USART2: aquí llegan el evento de línea IDLE y los errores de recepción. */
void USART2_IRQHandler(void)
{
    HAL_UART_IRQHandler(&huart2); // la HAL revisa las banderas de USART2 y dispara los callbacks
}

/* Manejador de interrupción del stream 5 de DMA1: aquí llegan "buffer lleno" (TC) y errores del DMA.
   Sin esta función, la HAL nunca se entera de que el DMA terminó de transferir. */
void DMA1_Stream5_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_usart2_rx); // la HAL procesa las banderas del DMA y avisa a la UART
}

/* Llamada automáticamente por HAL_UART_Init() justo antes de escribir los registros de USART.
   Escribimos nuestra propia versión porque la HAL la define como __weak.
   Prepara todo el hardware alrededor de USART2: relojes, pines, stream de DMA y NVIC. */
void HAL_UART_MspInit(UART_HandleTypeDef *huart)
{
    GPIO_InitTypeDef gpio = {0};

    if (huart->Instance != USART2) { // solo actúa si se está inicializando USART2
        return;
    }

    /* 1. Señales de reloj: USART2, sus pines (GPIOA) y el controlador DMA (DMA1) */
    __HAL_RCC_USART2_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    /* 2. Pines: PA2 = TX, PA3 = RX, ambos como función alternativa AF7 --> USART2 */
    gpio.Pin       = GPIO_PIN_2 | GPIO_PIN_3;
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_PULLUP;          // la señal reposa en alto
    gpio.Speed     = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = GPIO_AF7_USART2;
    HAL_GPIO_Init(GPIOA, &gpio);

    /* 3. DMA: según la tabla del STM32F411, el stream 5 canal 4 corresponde a la petición USART2_RX */
    hdma_usart2_rx.Instance                 = DMA1_Stream5;         // selecciona el stream 5 de DMA1
    hdma_usart2_rx.Init.Channel             = DMA_CHANNEL_4;        // selecciona el canal 4 dentro del stream 5
    hdma_usart2_rx.Init.Direction           = DMA_PERIPH_TO_MEMORY; // transfiere del periférico (USART2) hacia la memoria RAM
    hdma_usart2_rx.Init.PeriphInc           = DMA_PINC_DISABLE;     /* la dirección del periférico es fija (siempre el registro DR) */
    hdma_usart2_rx.Init.MemInc              = DMA_MINC_ENABLE;      /* la dirección de memoria avanza byte a byte en rx_dma_buf */
    hdma_usart2_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;  // tamaño de cada lectura en el periférico: 1 byte
    hdma_usart2_rx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;  // tamaño de cada escritura en RAM: 1 byte
    hdma_usart2_rx.Init.Mode                = DMA_NORMAL;           /* se detiene al llenar RX_DMA_SIZE bytes (no es circular) */
    hdma_usart2_rx.Init.Priority            = DMA_PRIORITY_HIGH;    // prioridad alta del canal DMA
    hdma_usart2_rx.Init.FIFOMode            = DMA_FIFOMODE_DISABLE; // modo directo sin cola FIFO interna del DMA
    if (HAL_DMA_Init(&hdma_usart2_rx) != HAL_OK) { // aplica la configuración del DMA
        Error_Handler();
    }
    __HAL_LINKDMA(huart, hdmarx, hdma_usart2_rx); /* enlaza el manejador de UART con su manejador de DMA RX */

    /* 4. NVIC: habilita las interrupciones del stream DMA (TC) y de USART2 (IDLE y errores) */
    HAL_NVIC_SetPriority(DMA1_Stream5_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream5_IRQn);
    HAL_NVIC_SetPriority(USART2_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
}

/* Llamada por la HAL, dentro de una interrupción, cuando llegó un bloque (por línea IDLE o buffer lleno TC).
   Sobrescribimos la función __weak de la HAL.
   Size = cantidad de bytes escritos en rx_dma_buf. Anuncia el bloque y reinicia la recepción. */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
    if (huart->Instance == USART2) {
        rx_event_size = Size;                               // guarda cuántos bytes llegaron
        rx_event_type = HAL_UARTEx_GetRxEventType(huart);   // consulta si terminó por IDLE, TC o HT
        rx_event_ready = true;                              // avisa a app_loop() que ya hay un bloque listo
        uart2_start_rx();                                   /* el DMA vuelve a llenar el mismo buffer desde la posición 0 */
    }
}

/* Llamada por la HAL, dentro de una interrupción, cuando USART2 o su DMA reportan un error.
   Sobrescribimos la función __weak de la HAL.
   En modo DMA cualquier error detiene la recepción, así que registra el error y la reinicia. */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART2) {
        rx_last_error = HAL_UART_GetError(huart); // guarda el código del error
        rx_error_count++;                         // incrementa el contador
        uart2_start_rx();                         // reinicia la recepción por DMA
    }
}

/* ---- Funciones privadas ------------------------------------------------ */

/* Llena la estructura de USART2 y llama a HAL_UART_Init(). Los relojes, pines, DMA y NVIC
   se configuran dentro de HAL_UART_MspInit(), a la que HAL_UART_Init() llama automáticamente. */
static void uart2_init(void)
{
    huart2.Instance          = USART2;
    huart2.Init.BaudRate     = 115200U;
    huart2.Init.WordLength   = UART_WORDLENGTH_8B;
    huart2.Init.StopBits     = UART_STOPBITS_1;
    huart2.Init.Parity       = UART_PARITY_NONE;
    huart2.Init.Mode         = UART_MODE_TX_RX;
    huart2.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    huart2.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart2) != HAL_OK) { // configura USART2 y llama a HAL_UART_MspInit()
        Error_Handler();
    }
}

/* Inicia una recepción por DMA en rx_dma_buf que termina al detectar línea IDLE o al llenarse
   el buffer. La HAL también activa el evento de mitad de transferencia (HT); aquí lo deshabilitamos. */
static void uart2_start_rx(void)
{
    if (HAL_UARTEx_ReceiveToIdle_DMA(&huart2, rx_dma_buf, RX_DMA_SIZE) == HAL_OK) {
        __HAL_DMA_DISABLE_IT(&hdma_usart2_rx, DMA_IT_HT); // apaga interrupción de Half-Transfer para no partir bloques a la mitad
    }
}

/* Envía una cadena de C y espera hasta que se haya transmitido (bloqueante, igual que en Stage 1). */
static void uart2_send_text(const char *text)
{
    (void)HAL_UART_Transmit(&huart2, (const uint8_t *)text,
                            (uint16_t)strlen(text), TX_TIMEOUT_MS);
}

/* Imprime un bloque recibido con el formato [EVENTO size bytes] 'texto', leyendo directamente
   de rx_dma_buf. Los bytes que no son imprimibles (como \r o \n) se muestran como '.'. */
static void print_block(uint32_t event_type, uint16_t size)
{
    char name[5];                       /* espacio para "IDLE" + '\0' */
    char text[RX_DMA_SIZE + 1U];        // copia imprimible del bloque recibido (+1 para '\0')
    char msg[RX_DMA_SIZE + 32U];        // mensaje final formateado para enviar por UART

    if (size > RX_DMA_SIZE) {
        size = RX_DMA_SIZE;             /* protección: nunca leer más allá del tamaño del buffer */
    }
    for (uint16_t i = 0U; i < size; i++) {
        uint8_t byte_aux = rx_dma_buf[i]; // lee cada byte del buffer DMA
        // verifica que el carácter ASCII se pueda imprimir; si no, lo reemplaza por '.'
        text[i] = ((byte_aux >= 0x20U) && (byte_aux < 0x7FU)) ? (char)byte_aux : '.';
    }
    text[size] = '\0'; // termina la cadena de texto
    event_name(event_type, name, sizeof name); // obtiene el nombre del evento ("IDLE", "TC", etc.)
    (void)snprintf(msg, sizeof msg, "[%s %2u bytes] '%s'\r\n",
                   name, (unsigned int)size, text); // construye el mensaje completo
    uart2_send_text(msg); // envía el resultado por UART
}

/* Escribe el nombre del evento reportado por HAL_UARTEx_GetRxEventType() dentro de name[],
   un arreglo que pertenece al llamador (mismo patrón que rx_ring_get()). */
static void event_name(uint32_t event_type, char *name, size_t name_size)
{
    switch (event_type) {
    case HAL_UART_RXEVENT_IDLE: // la línea quedó en reposo tras recibir datos
        (void)snprintf(name, name_size, "IDLE");
        break;
    case HAL_UART_RXEVENT_TC:   // Transfer Complete: se llenaron los 32 bytes del buffer
        (void)snprintf(name, name_size, "TC");
        break;
    case HAL_UART_RXEVENT_HT:   // Half Transfer: mitad del buffer (deshabilitado, no debería aparecer)
        (void)snprintf(name, name_size, "HT");
        break;
    default:                    // cualquier otro caso inesperado
        (void)snprintf(name, name_size, "?");
        break;
    }
}

/* Core/app_2_interrupt/app.c — Stage 2: recepción por interrupción, buffer circular e intérprete de comandos */
#include "app.h"
#include "stm32f4xx_hal.h"
#include "system.h"
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include "cmd_parser.h"
#include "commands.h"

#define TX_TIMEOUT_MS   100U    /* Tiempo máximo (en ms) para esperar una transmisión por UART */
#define RX_RING_SIZE    64U     /* Tamaño del buffer circular (debe ser potencia de 2 para usar máscara de bits) */
#define LINE_MAX_LEN    63U     /* Longitud máxima de una línea de comando, sin contar el '\0' */

static UART_HandleTypeDef huart2;           // manejador de USART2 (solo en este archivo)
static uint8_t rx_byte;                     /* la HAL guarda aquí cada byte recién recibido */
static uint8_t rx_ring[RX_RING_SIZE];       // arreglo usado como buffer circular (ring buffer)
static volatile uint16_t rx_head = 0U;      /* índice de escritura: solo lo modifica la interrupción */
static volatile uint16_t rx_tail = 0U;      /* índice de lectura: solo lo modifica app_loop() */
static volatile uint32_t rx_error_count = 0U; // contador total de errores de UART detectados
static volatile uint32_t rx_last_error = 0U;  // código del último error reportado por la HAL

static char line[LINE_MAX_LEN + 1U];        // arreglo para armar la línea de comando (+1 para el '\0')
static uint16_t line_len = 0U;              // cuántos caracteres lleva la línea actual
static bool line_too_long = false;          // bandera que indica si el usuario escribió más de LINE_MAX_LEN caracteres

/* Declaración de las funciones de este archivo */
static void uart2_init(void);
static void uart2_start_rx(void);
static void uart2_send_text(const char *text);
static void rx_ring_put(uint8_t byte_to_put);
static bool rx_ring_get(uint8_t *byte_to_get);
static void line_add_byte(uint8_t new_byte);
static void line_execute(void);

/* Corre una sola vez al arrancar, después del reloj y del heartbeat.
   Configura USART2, imprime el mensaje inicial y arranca la primera recepción por interrupción. */
void app_init(void)
{
    uart2_init(); // configura pines, periférico USART2 e interrupción en NVIC
    uart2_send_text("\r\nStage 2: interrupt reception.\r\n> "); // envía mensaje de bienvenida y prompt
    uart2_start_rx(); // deja armada la recepción de 1 byte por interrupción
}

/* Corre siempre porque se llama desde el while(1) de main().
   Saca cada byte que la interrupción guardó en el buffer circular, lo pasa al ensamblador
   de líneas y luego reporta cualquier error ocurrido en la UART. */
void app_loop(void)
{
    static uint32_t reported_errors = 0U; // recuerda cuántos errores ya se imprimieron
    uint8_t byte_aux;                     // variable temporal para sacar un byte del ring
    char msg[64];                         // arreglo para armar el mensaje de error

    /* 1. Entrega al ensamblador de líneas cada byte disponible en el buffer circular */
    while (rx_ring_get(&byte_aux)) { // mientras haya bytes sin leer en rx_ring
        line_add_byte(byte_aux);     // agrega el byte a la línea actual (y ejecuta si es Enter)
    }

    /* 2. Reporta los errores de recepción vistos por la interrupción */
    if (rx_error_count != reported_errors) { // si ocurrió al menos un error nuevo
        reported_errors = rx_error_count;    // actualiza el conteo de errores ya reportados
        (void)snprintf(msg, sizeof msg, "\r\n[uart error 0x%02lX, reception restarted]\r\n",
                       (unsigned long)rx_last_error); // construye el mensaje con el código hexadecimal
        uart2_send_text(msg); // envía el aviso de error por UART
    }
}

/* ---- Lado de las interrupciones ---------------------------------------- */

/* Manejador de interrupción de USART2: su nombre debe coincidir con la tabla de vectores.
   Solo pasa el evento a la HAL, quien revisa las banderas del periférico para saber qué ocurrió. */
void USART2_IRQHandler(void)
{
    HAL_UART_IRQHandler(&huart2); // procesa la interrupción y llama al callback correspondiente
}

/* Llamada por la HAL, dentro de la interrupción, cuando llegó el byte solicitado.
   Escribimos nuestra propia versión porque la HAL define esta función como __weak
   (una función vacía por defecto), así que el enlazador usa esta en su lugar.
   Guarda el byte en el buffer circular y vuelve a pedir el siguiente byte. */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART2) { // verifica que la interrupción corresponda a USART2
        rx_ring_put(rx_byte);        // guarda el byte recibido en el buffer circular
        uart2_start_rx();            /* pide a la HAL el siguiente byte por interrupción */
    }
}

/* Llamada por la HAL, dentro de la interrupción, cuando USART2 reporta un error.
   Sobrescribimos la función __weak de la HAL para registrar el error y reiniciar la recepción. */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART2) {
        rx_last_error = HAL_UART_GetError(huart); // obtiene el código del error (overrun, framing, ruido,..)
        rx_error_count++;                         // incrementa el contador de errores
        uart2_start_rx();                         /* un overrun detiene la recepción: hay que arrancarla de nuevo */
    }
}

/* ---- Funciones  ------------------------------------------------ */

/* Configura USART2 a 115200 8N1 en PA2/PA3 y habilita sus interrupciones hacia la CPU.
   Los pasos 1 a 3 son iguales que en Stage 1; el paso 4 (NVIC) es nuevo. */
static void uart2_init(void)
{
    GPIO_InitTypeDef gpio = {0}; // estructura de configuración de pines GPIO

    /* 1. Señal de reloj para USART2 (APB1) y GPIOA (sus pines) */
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

    /* 4. NVIC: habilita las interrupciones de USART2 con prioridad 2 (mayor que prioridad 3 del heartbeat) */
    HAL_NVIC_SetPriority(USART2_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
}

/* Pide a la HAL recibir un byte por interrupción y guardarlo en rx_byte.
   Retorna de inmediato; el byte llegará después mediante HAL_UART_RxCpltCallback(). */
static void uart2_start_rx(void)
{
    /* HAL_BUSY es normal después de un error de trama o ruido: la recepción sigue corriendo */
    (void)HAL_UART_Receive_IT(&huart2, &rx_byte, 1U); // void indica que se descarta el estado devuelto
}

/* Envía una cadena de C y espera hasta que se haya transmitido (es bloqueante, igual que en Stage 1). */
static void uart2_send_text(const char *text)
{
    (void)HAL_UART_Transmit(&huart2, (const uint8_t *)text,
                            (uint16_t)strlen(text), TX_TIMEOUT_MS);
}

/* Buffer circular, lado productor: solo se llama desde la interrupción.
   Guarda byte_to_put en rx_head. Si el buffer está lleno, el byte se descarta. */
static void rx_ring_put(uint8_t byte_to_put)
{
    uint16_t next = (uint16_t)((rx_head + 1U) & (RX_RING_SIZE - 1U)); // calcula siguiente posición envolviendo a 0 al llegar a 64

    if (next != rx_tail) { // si next alcanza a rx_tail, el buffer está lleno y no se sobrescribe
        rx_ring[rx_head] = byte_to_put; // almacena el byte en la cabeza
        rx_head = next;                 // avanza la cabeza
    }
}

/* Buffer circular, lado consumidor: solo se llama desde app_loop().
   Copia el byte más antiguo en *byte_to_get. Devuelve false si el buffer está vacío. */
static bool rx_ring_get(uint8_t *byte_to_get)
{
    if (rx_tail == rx_head) { // si cola y cabeza son iguales, no hay datos nuevos
        return false;
    }
    *byte_to_get = rx_ring[rx_tail]; // lee el byte en la posición de la cola
    rx_tail = (uint16_t)((rx_tail + 1U) & (RX_RING_SIZE - 1U)); // avanza la cola envolviendo al llegar a 64
    return true;
}

/* Agrega un byte recibido a la línea que se está escribiendo y hace eco por UART.
   Presionar Enter (\r, \n o \r\n) termina la línea y llama a line_execute(). */
static void line_add_byte(uint8_t new_byte)
{
    static uint8_t previous_byte = 0U; // recuerda el byte anterior para detectar secuencias "\r\n"

    if ((new_byte == '\n') && (previous_byte == '\r')) {
        previous_byte = new_byte;
        return;                         /* segunda mitad de "\r\n": el Enter ya se procesó con el '\r' */
    }
    previous_byte = new_byte; // guarda el byte actual para la próxima llamada

    if ((new_byte == '\r') || (new_byte == '\n')) {     /* fin de línea */
        uart2_send_text("\r\n"); // hace salto de línea en la terminal
        line_execute();          // interpreta y ejecuta el comando recibido
        uart2_send_text("> ");   // muestra el prompt para el siguiente comando
    } else if (line_len < LINE_MAX_LEN) { // si todavía cabe en el arreglo line[]
        line[line_len] = (char)new_byte;  // guarda el carácter
        line_len++;                       // avanza la longitud de la línea
        (void)HAL_UART_Transmit(&huart2, &new_byte, 1U, TX_TIMEOUT_MS); /* hace eco del carácter hacia la terminal */
    } else {
        line_too_long = true;           /* sigue leyendo hasta el Enter, pero marcará la línea como demasiado larga */
    }
}

/* Convierte la línea terminada en una cadena de C, la analiza y ejecuta el comando;
   luego limpia la línea para la siguiente. Las líneas vacías se ignoran. */
static void line_execute(void)
{
    cmd_t cmd;      // estructura donde cmd_parse guardará el comando y sus argumentos
    char reply[96]; // arreglo para recibir el texto de respuesta del comando

    if (line_too_long) { // si se superó LINE_MAX_LEN
        uart2_send_text("error: line too long\r\n");
    } else {
        line[line_len] = '\0';   /* coloca el carácter nulo final que exige toda cadena de C */
        if (cmd_parse(line, &cmd)) {   /* devuelve false si la línea estaba vacía */
            commands_execute(&cmd, reply, sizeof reply); // ejecuta el comando y escribe la respuesta en reply
            uart2_send_text(reply);   // envía la respuesta por UART
            uart2_send_text("\r\n"); // envía salto de línea
        }
    }
    line_len = 0U;          // reinicia la longitud para la próxima línea
    line_too_long = false;  // limpia la bandera de error de longitud
}
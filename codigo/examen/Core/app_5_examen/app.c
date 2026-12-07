/* Core/app_5_examen/app.c — transmisión por DMA, comandos, MCO, acelerómetro MPU-6050, RTC y OLED */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "stm32f4xx_hal.h"
#include "app.h"
#include "system.h"
#include "cmd_parser.h"
#include "commands.h"
#include "mco.h"
#include "servo.h"          /* punto 7: servomotor MG996R en PB8 (TIM4_CH3, 50 Hz) */
#include "app_config.h"     /* tablero de módulos: APP_USE_MPU6050, APP_USE_RTC, APP_USE_OLED */
#if APP_USE_MPU6050
#include "mpu6050.h"
#endif
#if APP_USE_RTC
#include "ds1307.h"
#endif
#if APP_USE_OLED
#include "display.h"
#endif

#define RX_BLOCK_SIZE   32U     
#define TX_BUF_SIZE     512U    /* capacidad de los buffers de transmisión (encolado y DMA) */
#define LINE_MAX_LEN    63U     /* longitud máxima de una línea de comando, sin contar el '\0' */

/* Estructura de cada bloque de recepción para el doble buffer (ping-pong) */
typedef struct {
    uint8_t data[RX_BLOCK_SIZE]; /* el DMA escribe los bytes recibidos aquí */
    volatile uint16_t size; /* cantidad de bytes recibidos; válida cuando ready es true */
    volatile bool ready; /* true: el bloque ya le pertenece a app_loop() para leerlo */
} rx_block_t;

static rx_block_t rx_block[2]; /* los dos bloques: A (0) y B (1) */
static volatile uint8_t rx_dma_index = 0U; /* índice del bloque que el DMA está llenando ahora */
static volatile bool rx_paused = false;  /* true si ambos bloques estaban ocupados: recepción pausada */
static volatile uint32_t rx_pause_count = 0U; // cuántas veces se pausó la recepción por saturación

static UART_HandleTypeDef huart2;    // manejador de USART2
static DMA_HandleTypeDef hdma_usart2_rx; /* static: la HAL guarda un puntero a él para recepción */
static DMA_HandleTypeDef hdma_usart2_tx; /* static: la HAL guarda un puntero a él para transmisión */
static uint8_t tx_fill[TX_BUF_SIZE];  /* app_loop() va acumulando aquí el texto que quiere enviar */
static uint16_t tx_fill_len = 0U;    // cuántos bytes esperan en tx_fill[] para enviarse
static uint8_t tx_dma_buf[TX_BUF_SIZE]; /* el DMA lee desde aquí mientras transmite sin bloquear la CPU */
static volatile bool tx_busy = false;  /* true mientras el DMA está ocupado enviando tx_dma_buf */
static volatile uint32_t rx_error_count = 0U; // total de errores detectados en la UART/DMA
static volatile uint32_t rx_last_error = 0U;    // código del último error ocurrido

static char line[LINE_MAX_LEN + 1U];        // buffer para armar la línea de comando (+1 para '\0')
static uint16_t line_len = 0U;              // longitud actual de la línea escrita
static bool line_too_long = false;       // true si la línea superó LINE_MAX_LEN caracteres

/* Prototipos de funciones privadas */
static void uart2_init(void);
static void uart2_start_rx(void);
static void uart2_send_bytes(const uint8_t *data, uint16_t length);
static void uart2_send_text(const char *text);
static void uart2_flush(void);
static void line_add_byte(uint8_t new_byte);
static void line_execute(void);

/* Corre una sola vez al arrancar, después del reloj y del heartbeat.
   Configura USART2, su DMA, MCO1, el MPU-6050, el RTC y el OLED; imprime el mensaje inicial y arranca la primera recepción.
   También arranca el PWM de 50 Hz del servo (TIM4_CH3 en PB8) en 90 grados. */
void app_init(void)
{
    uart2_init();                       // configura USART2 y llama a HAL_UART_MspInit (RX y TX por DMA)
    mco_init();                         /* MCO1 en PA8 activo desde el arranque: PLL / 5 = 20 MHz */
    uart2_send_text("\r\nExamen: UART commands, MPU-6050 at 1 kHz, RTC, OLED and servo.\r\n"); // encola el mensaje inicial en tx_fill[]
    servo_init();                       /* TIM4_CH3 en PB8: 50 Hz, pulso de 1275 us = 90 grados (centro medido) */
    uart2_send_text("servo: 90 deg (1275 us, 50 Hz) on PB8, type servo <0..180>\r\n");
#if APP_USE_MPU6050
    i2c1_Init();                        /* I2C1 en PB6 (SCL) y PB7 (SDA) a 400 kHz */
    if (mpu6050_init()) {               /* reset, despertar, ±2 g, 1 kHz e INT; si el sensor no está, la tarjeta sigue funcionando */
        uart2_send_text("mpu6050: ok, sampling at 1 kHz on INT (PB0/A3), type mpu_rate or capture\r\n");
    } else {
        uart2_send_text("mpu6050: no answer at 0x68 (check wiring, then type mpu_init)\r\n");
    }
#endif
#if APP_USE_RTC
    i2c2_Init();                        /* I2C2 en PB10 (SCL) y PB9 (SDA) a 100 kHz, solo para RTC y OLED */
    if (!ds1307_is_present()) {         /* ¿responde algo en 0x68 del bus I2C2? */
        uart2_send_text("rtc: no answer at 0x68 on i2c2 (check wiring and battery)\r\n");
    } else if (!ds1307_is_running()) {  /* responde, pero el bit CH está en 1: oscilador detenido */
        uart2_send_text("rtc: stopped (CH = 1), type rtc_set_time hh mm ss\r\n");
    } else {
        uart2_send_text("rtc: running, type rtc_get\r\n");
    }
#endif
#if APP_USE_OLED
    if (display_init()) {               /* SSD1306 en 0x3C del mismo bus I2C2 (va después de i2c2_Init) */
        uart2_send_text("oled: ok at 0x3C on i2c2, type oled accel or oled rtc\r\n");
    } else {
        uart2_send_text("oled: no answer at 0x3C on i2c2 (check wiring, retrying every 2 s)\r\n");
    }
#endif
    uart2_send_text("> ");              /* prompt para el primer comando */
    uart2_start_rx();                   // inicia la recepción por DMA sobre el bloque A (índice 0)
}

/* Corre siempre porque se llama desde main(). Procesa el siguiente bloque cuando el DMA lo termina,
   lo devuelve al DMA, reanuda la recepción si estaba pausada y lanza envíos pendientes por DMA. */
void app_loop(void)
{
    static uint8_t read_index = 0U;       // índice del bloque que le toca leer a app_loop() (alterna 0 y 1)
    static uint32_t reported_errors = 0U; // cantidad de errores ya avisados por consola
    static uint32_t reported_pauses = 0U; // cantidad de pausas ya avisadas por consola
    char msg[64];                         // buffer temporal para formatear avisos

    /* 1. Procesa el siguiente bloque, si el DMA ya terminó de llenarlo */
    if (rx_block[read_index].ready) {
        bool restart_aux; // guardará si la recepción estaba pausada esperando un bloque libre

        for (uint16_t i = 0U; i < rx_block[read_index].size; i++) {
            line_add_byte(rx_block[read_index].data[i]); // entrega cada byte al ensamblador de líneas
        }

        __disable_irq();   /* sección crítica: devuelve el bloque sin interferencia de interrupciones */
        rx_block[read_index].ready = false; // el bloque queda libre otra vez para el DMA
        restart_aux = rx_paused;   // revisa si la recepción se había pausado por falta de bloque libre
        rx_paused = false;   // limpia la bandera de pausa
        __enable_irq();   // rehabilita interrupciones

        if (restart_aux) {
            rx_dma_index = read_index;  /* la recepción esperaba justo este bloque recién liberado */
            uart2_start_rx();    // reactiva la recepción por DMA en este bloque
        }
        read_index = (uint8_t)(1U - read_index); /* alterna entre los bloques: 0 -> 1 -> 0 (A, B, A...) */
    }

    /* 2. Reporta los errores o pausas que ocurrieron en las interrupciones */
    if (rx_error_count != reported_errors) {
        reported_errors = rx_error_count;
        (void)snprintf(msg, sizeof msg, "\r\n[uart error 0x%02lX, reception restarted]\r\n",
                       (unsigned long)rx_last_error); // construye aviso con código de error
        uart2_send_text(msg); // lo encola para transmisión por DMA
    }
    if (rx_pause_count != reported_pauses) {
        reported_pauses = rx_pause_count;
        uart2_send_text("\r\n[reception paused: both blocks busy, data lost]\r\n"); // avisa que ambos bloques estuvieron ocupados
    }

    /* 3. Comandos que siguen trabajando después de responder (send imprime la captura,
          rtc_newyear imprime cada segundo). Solo se pide una línea si cabe en tx_fill[]:
          así "send" avanza al ritmo de la UART y no se pierde ninguna línea. */
    {
        static bool prompt_showing = true;   // true: la última cosa enviada fue el prompt "> "
        char poll_line[160];   // línea que entrega commands_poll()
        bool finished;         // true cuando fue la última línea de la tarea

        if (((TX_BUF_SIZE - tx_fill_len) >= (sizeof poll_line + 8U)) &&
            commands_poll(poll_line, sizeof poll_line, &finished)) {
            if (prompt_showing) {
                uart2_send_text("\r");         // vuelve al inicio de la línea: escribe encima del "> " ya mostrado
            }
            uart2_send_text(poll_line);
            uart2_send_text(finished ? "\r\n> " : "\r\n");   // al terminar se vuelve a mostrar el prompt
            prompt_showing = finished;
        }
    }

    /* 3b. Servo: si hay un barrido activo, cada 20 ms mueve la posición un poco. Nunca espera. */
    servo_poll();

#if APP_USE_MPU6050
    /* 4a. Vigilante del acelerómetro: si las muestras dejan de llegar (bus colgado, cable flojo,
           sensor que arrancó tarde), desbloquea I2C1 y reconfigura el MPU en silencio.
           Cuántas veces lo hizo se ve con el comando mpu_rate ("bus resets"). */
    mpu6050_poll();
#endif

#if APP_USE_OLED
    /* 4. OLED: avanza el envío de la imagen por DMA y, cada ~100 ms, dibuja la siguiente.
          Nunca espera: si el DMA sigue ocupado, retorna enseguida. */
    display_poll();
#endif

    /* 5. Empieza a enviar por DMA el texto que está esperando en tx_fill[] */
    uart2_flush();
}

/* ---- Lado de las interrupciones ---------------------------------------- */

/* Manejador de interrupción de USART2: aquí llegan la línea IDLE, los errores y el fin de transmisión (TC). */
void USART2_IRQHandler(void)
{
    HAL_UART_IRQHandler(&huart2); // delega a la HAL el despacho de interrupciones de USART2
}

/* Manejador de interrupción de DMA1 stream 5: aquí llegan RX "bloque lleno" (TC) y errores del DMA de recepción. */
void DMA1_Stream5_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_usart2_rx);
}

/* Manejador de interrupción de DMA1 stream 6: el stream de transmisión reporta aquí su avance/fin. */
void DMA1_Stream6_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_usart2_tx);
}

/* Llamada por HAL_UART_Init() justo antes de escribir los registros de USART.
   Prepara todo lo que rodea a USART2: relojes, pines, streams de DMA (RX y TX) y NVIC. */
void HAL_UART_MspInit(UART_HandleTypeDef *huart)
{
    GPIO_InitTypeDef gpio = {0};

    if (huart->Instance != USART2) { // solo configura si el llamado es para USART2
        return;
    }

    /* 1. Señales de reloj: USART2, sus pines (GPIOA) y el controlador DMA (DMA1) */
    __HAL_RCC_USART2_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    /* 2. Pines: PA2 = TX, PA3 = RX, ambos entregados a USART2 mediante AF7 */
    gpio.Pin       = GPIO_PIN_2 | GPIO_PIN_3;
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_PULLUP;          // línea UART en reposo se mantiene en alto
    gpio.Speed     = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = GPIO_AF7_USART2;
    HAL_GPIO_Init(GPIOA, &gpio);

    /* 3a. DMA para RX: stream 5, canal 4 es la línea de petición de USART2_RX */
    hdma_usart2_rx.Instance                 = DMA1_Stream5;
    hdma_usart2_rx.Init.Channel             = DMA_CHANNEL_4;
    hdma_usart2_rx.Init.Direction           = DMA_PERIPH_TO_MEMORY; // periférico -> RAM
    hdma_usart2_rx.Init.PeriphInc           = DMA_PINC_DISABLE;     // dirección fija del registro de datos de UART
    hdma_usart2_rx.Init.MemInc              = DMA_MINC_ENABLE;      // avanza la dirección en el bloque RX
    hdma_usart2_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_usart2_rx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
    hdma_usart2_rx.Init.Mode                = DMA_NORMAL;           // se detiene al llenar un bloque de 32 bytes
    hdma_usart2_rx.Init.Priority            = DMA_PRIORITY_HIGH;    // recepción tiene prioridad alta sobre TX
    hdma_usart2_rx.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_usart2_rx) != HAL_OK) {
        Error_Handler();
    }
    __HAL_LINKDMA(huart, hdmarx, hdma_usart2_rx); // enlaza el DMA de recepción con huart2

    /* 3b. DMA para TX: stream 6, canal 4 es la línea de petición de USART2_TX */
    hdma_usart2_tx.Instance                 = DMA1_Stream6;
    hdma_usart2_tx.Init.Channel             = DMA_CHANNEL_4;
    hdma_usart2_tx.Init.Direction           = DMA_MEMORY_TO_PERIPH; // RAM -> periférico
    hdma_usart2_tx.Init.PeriphInc           = DMA_PINC_DISABLE;     /* siempre escribe al mismo registro de datos */
    hdma_usart2_tx.Init.MemInc              = DMA_MINC_ENABLE;      /* avanza a la siguiente posición de tx_dma_buf */
    hdma_usart2_tx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_usart2_tx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
    hdma_usart2_tx.Init.Mode                = DMA_NORMAL;           // envía la cantidad indicada y se detiene
    hdma_usart2_tx.Init.Priority            = DMA_PRIORITY_LOW;     // transmisión tiene menor prioridad que recepción
    hdma_usart2_tx.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_usart2_tx) != HAL_OK) {
        Error_Handler();
    }
    __HAL_LINKDMA(huart, hdmatx, hdma_usart2_tx); // enlaza el DMA de transmisión con huart2

    /* 4. NVIC: habilita las interrupciones de ambos streams de DMA (RX y TX) y de USART2 */
    HAL_NVIC_SetPriority(DMA1_Stream5_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream5_IRQn);
    HAL_NVIC_SetPriority(DMA1_Stream6_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream6_IRQn);
    HAL_NVIC_SetPriority(USART2_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
}

/* Llamada por la HAL, dentro de una interrupción, cuando llegó un bloque (por IDLE o TC).
   Sobrescribimos la función __weak de la HAL.
   Entrega el bloque lleno a app_loop() y arranca la recepción en el otro bloque, si está libre. */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
    if ((huart->Instance == USART2) &&
        (HAL_UARTEx_GetRxEventType(huart) != HAL_UART_RXEVENT_HT)) { // ignora eventos de mitad de buffer (HT) por seguridad
        uint8_t filled_index = rx_dma_index;                  // bloque que acaba de llenarse
        uint8_t other_index = (uint8_t)(1U - filled_index);   // el otro bloque del par ping-pong

        rx_block[filled_index].size = Size;  // guarda cuántos bytes llegaron
        rx_block[filled_index].ready = true;  /* desde ahora le pertenece a app_loop() para procesarlo */
        if (!rx_block[other_index].ready) {  // si el otro bloque está libre
            rx_dma_index = other_index;   /* cambia el DMA al otro bloque y arranca sin perder tiempo */
            uart2_start_rx();
        } else {
            rx_paused = true;     /* ambos bloques ocupados: app_loop() reanudará cuando libere uno */
            rx_pause_count++;
        }
    }
}

/* Llamada por la HAL, dentro de una interrupción, cuando el último byte terminó de salir por USART2.
   Sobrescribimos la función __weak de la HAL.
   Libera la transmisión para que uart2_flush() pueda enviar el siguiente texto pendiente. */
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART2) {
        tx_busy = false; // marca que el DMA TX ya está libre
    }
}

/* Llamada por la HAL, dentro de una interrupción, cuando USART2 o su DMA reportan un error. */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART2) {
        rx_last_error = HAL_UART_GetError(huart); // guarda el código del error
        rx_error_count++;                         // incrementa el contador de errores
        if (huart->gState == HAL_UART_STATE_READY) {
            tx_busy = false;      /* si el error ocurrió en transmisión, también libera tx_busy */
        }
        if (!rx_paused) {        // si no estamos esperando bloque libre en ping-pong
            uart2_start_rx();  /* todo error detiene la recepción: la reinicia */
        }
    }
}

/* ---- Funciones privadas ------------------------------------------------ */

/* Llena el manejador de USART2 y llama a HAL_UART_Init(). Los relojes, pines, DMA y NVIC
   se configuran dentro de HAL_UART_MspInit(), a la que HAL_UART_Init() llama automáticamente. */
static void uart2_init(void)
{
    huart2.Instance  = USART2;
    huart2.Init.BaudRate = 115200U;
    huart2.Init.WordLength = UART_WORDLENGTH_8B;
    huart2.Init.StopBits = UART_STOPBITS_1;
    huart2.Init.Parity = UART_PARITY_NONE;
    huart2.Init.Mode = UART_MODE_TX_RX;
    huart2.Init.HwFlowCtl  = UART_HWCONTROL_NONE;
    huart2.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart2) != HAL_OK) {
        Error_Handler();
    }
}

/* Inicia una recepción por DMA en el bloque rx_dma_index, terminando al detectar línea IDLE
   o al llenarse el bloque. La HAL también habilita HT; aquí lo deshabilitamos. */
static void uart2_start_rx(void)
{
    if (HAL_UARTEx_ReceiveToIdle_DMA(&huart2, rx_block[rx_dma_index].data,
                                     RX_BLOCK_SIZE) == HAL_OK) {
        __HAL_DMA_DISABLE_IT(&hdma_usart2_rx, DMA_IT_HT); // apaga interrupción de Half-Transfer
    }
}

/* Agrega bytes al buffer de texto pendiente por enviar (tx_fill) y retorna de inmediato.
   Si no caben completos, se descarta todo el fragmento: nada espera ni se recorta. */
static void uart2_send_bytes(const uint8_t *data, uint16_t length)
{
    if (length > (TX_BUF_SIZE - tx_fill_len)) { // verifica si hay espacio suficiente en tx_fill[]
        return; // no cabe: descarta el bloque para no bloquear la CPU
    }
    memcpy(&tx_fill[tx_fill_len], data, length); // copia los bytes al final de tx_fill[]
    tx_fill_len = (uint16_t)(tx_fill_len + length); // actualiza la cantidad de bytes en espera
}

/* Agrega una cadena de C al texto pendiente por enviar (usa uart2_send_bytes()). */
static void uart2_send_text(const char *text)
{
    uart2_send_bytes((const uint8_t *)text, (uint16_t)strlen(text));
}

/* Se llama al final de cada app_loop(). Si el DMA TX está libre y hay texto esperando,
   lo copia a tx_dma_buf y arranca el DMA, así app_loop() puede seguir acumulando texto nuevo en tx_fill. */
static void uart2_flush(void)
{
    if ((!tx_busy) && (tx_fill_len > 0U)) { // si no hay transmisión activa y hay datos por enviar
        memcpy(tx_dma_buf, tx_fill, tx_fill_len); // copia los datos al buffer exclusivo del DMA
        tx_busy = true;                 /* se marca antes de iniciar: el callback puede ocurrir muy rápido */
        if (HAL_UART_Transmit_DMA(&huart2, tx_dma_buf, tx_fill_len) == HAL_OK) { // arranca el envío por DMA
            tx_fill_len = 0U;           // vacía tx_fill[] porque ya pasó a tx_dma_buf[]
        } else {
            tx_busy = false;            /* no pudo iniciar: libera tx_busy para reintentar en el siguiente ciclo */
        }
    }
}

/* Agrega un byte recibido a la línea que se está escribiendo y lo encola para eco.
   Enter (\r, \n o \r\n) termina la línea y ejecuta line_execute(). */
static void line_add_byte(uint8_t new_byte)
{
    static uint8_t previous_byte = 0U; // recuerda el byte anterior para detectar "\r\n"

    if ((new_byte == '\n') && (previous_byte == '\r')) {
        previous_byte = new_byte;
        return;                         /* segunda mitad de "\r\n": el Enter ya se procesó con '\r' */
    }
    previous_byte = new_byte; // guarda el byte actual para la siguiente llamada

    if ((new_byte == '\r') || (new_byte == '\n')) {     /* fin de línea */
        uart2_send_text("\r\n"); // encola salto de línea
        line_execute();          // analiza y ejecuta el comando
        uart2_send_text("> ");   // encola el prompt para el siguiente comando
    } else if (line_len < LINE_MAX_LEN) { // si todavía cabe en line[]
        line[line_len] = (char)new_byte;  // agrega el carácter a la línea
        line_len++;                       // aumenta la longitud
        uart2_send_bytes(&new_byte, 1U);                /* eco: lo agrega a tx_fill[] para enviarlo por DMA */
    } else {
        line_too_long = true;           /* sigue leyendo hasta Enter, pero rechazará la línea */
    }
}

/* Convierte la línea terminada en cadena de C, la analiza y ejecuta el comando;
   luego limpia la línea para la siguiente. Las líneas vacías se ignoran. */
static void line_execute(void)
{
    cmd_t cmd;      // estructura para el comando y argumentos ya separados
    char reply[400]; // arreglo donde commands_execute escribirá la respuesta (400: cabe el help de cinco líneas)

    if (line_too_long) { // si excedió el tamaño máximo
        uart2_send_text("error: line too long\r\n");
    } else {
        line[line_len] = '\0';          /* agrega terminador nulo para cumplir el formato de string en C */
        if (cmd_parse(line, &cmd)) {    /* devuelve false si la línea estaba vacía */
            commands_execute(&cmd, reply, sizeof reply); // ejecuta el comando
            uart2_send_text(reply);                      // encola la respuesta
            uart2_send_text("\r\n");                     // encola salto de línea
        }
    }
    line_len = 0U;          // reinicia la longitud para la próxima línea
    line_too_long = false;  // limpia la bandera de error de longitud
}

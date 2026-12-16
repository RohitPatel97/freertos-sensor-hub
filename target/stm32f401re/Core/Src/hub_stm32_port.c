#include "hub_stm32_port.h"

#include "sensor_hub/config.h"
#include "sensor_hub/tx_queue.h"
#include "hub_bench.h"
#include "main.h"
#include "task.h"
#include <string.h>

static void record_tx(uint32_t submitted, uint32_t started, bool ok) {
    uint32_t now = hub_stm32_dwt_cycles();
    uint32_t n = hub_bench.transfers;
    if (!ok) hub_bench.tx_drops++;
    if (n < 100U) {
        hub_bench.uart_busy_us[n] = hub_stm32_cycles_to_us(now - started);
        hub_bench.latency_us[n] = hub_stm32_cycles_to_us(now - submitted);
        hub_bench.transfers = n + 1U;
    }
}

#if HUB_UART_DMA
static DMA_HandleTypeDef tx_dma;
static UART_HandleTypeDef *tx_uart;
static HubTxQueue queue;
static volatile uint32_t started_at;
static volatile bool running, failed;

static void tx_init(UART_HandleTypeDef *uart) {
    tx_uart = uart;
    __HAL_RCC_DMA1_CLK_ENABLE();
    tx_dma.Instance = DMA1_Stream6;
    tx_dma.Init.Channel = DMA_CHANNEL_4;
    tx_dma.Init.Direction = DMA_MEMORY_TO_PERIPH;
    tx_dma.Init.PeriphInc = DMA_PINC_DISABLE;
    tx_dma.Init.MemInc = DMA_MINC_ENABLE;
    tx_dma.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    tx_dma.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    tx_dma.Init.Mode = DMA_NORMAL;
    tx_dma.Init.Priority = DMA_PRIORITY_LOW;
    tx_dma.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&tx_dma) != HAL_OK) Error_Handler();
    __HAL_LINKDMA(uart, hdmatx, tx_dma);
    HAL_NVIC_SetPriority(DMA1_Stream6_IRQn, 6, 0);
    HAL_NVIC_SetPriority(USART2_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream6_IRQn);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
}

void DMA1_Stream6_IRQHandler(void) { HAL_DMA_IRQHandler(&tx_dma); }
void USART2_IRQHandler(void) { HAL_UART_IRQHandler(tx_uart); }

/* Only called from the equal-priority UART ISR or with both IRQs masked. */
static void pump(void) {
    while (!running && queue.count) {
        HubTxFrame *frame = hub_tx_head(&queue);
        started_at = hub_stm32_dwt_cycles();
        if (HAL_UART_Transmit_DMA(tx_uart, frame->bytes, frame->length) == HAL_OK) {
            running = true;
        } else {
            record_tx(frame->submitted, started_at, false);
            hub_tx_pop(&queue);
        }
    }
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *uart) {
    if (uart == tx_uart && running && !failed) {
        record_tx(hub_tx_head(&queue)->submitted, started_at, true);
        hub_tx_pop(&queue);
        running = false;
        pump();
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *uart) {
    if (uart == tx_uart && running) failed = true;
}
#endif

static bool port_lock(void *context, uint32_t timeout_ms) {
    HubStm32Port *port = (HubStm32Port *)context;
    return xSemaphoreTake(port->i2c_mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

static void port_unlock(void *context) {
    HubStm32Port *port = (HubStm32Port *)context;
    (void)xSemaphoreGive(port->i2c_mutex);
}

static bool port_read(void *context, uint8_t address, uint8_t reg,
                      uint8_t *data, size_t length) {
    HubStm32Port *port = (HubStm32Port *)context;
    if (length > UINT16_MAX) {
        return false;
    }
    return HAL_I2C_Mem_Read(port->i2c, (uint16_t)address << 1U, reg,
                            I2C_MEMADD_SIZE_8BIT, data, (uint16_t)length,
                            5U) == HAL_OK;
}

static bool port_write(void *context, uint8_t address, uint8_t reg,
                       const uint8_t *data, size_t length) {
    HubStm32Port *port = (HubStm32Port *)context;
    if (length > UINT16_MAX) {
        return false;
    }
    return HAL_I2C_Mem_Write(port->i2c, (uint16_t)address << 1U, reg,
                             I2C_MEMADD_SIZE_8BIT, (uint8_t *)data,
                             (uint16_t)length, 5U) == HAL_OK;
}

void hub_stm32_port_init(HubStm32Port *port, I2C_HandleTypeDef *i2c,
                         UART_HandleTypeDef *uart,
                         IWDG_HandleTypeDef *watchdog,
                         SemaphoreHandle_t i2c_mutex) {
    configASSERT(port != NULL);
    configASSERT(i2c != NULL);
    configASSERT(uart != NULL);
    configASSERT(i2c_mutex != NULL);
    port->i2c = i2c;
    port->uart = uart;
#if HUB_UART_DMA
    tx_init(uart);
#endif
    port->watchdog = watchdog;
    port->i2c_mutex = i2c_mutex;
}

void hub_stm32_bus_init(HubI2cBus *bus, HubStm32Port *port) {
    configASSERT(bus != NULL);
    configASSERT(port != NULL);
    bus->context = port;
    bus->lock = port_lock;
    bus->unlock = port_unlock;
    bus->read = port_read;
    bus->write = port_write;
    bus->max_retries = HUB_I2C_MAX_RETRIES;
    bus->transactions = 0U;
    bus->retries = 0U;
    bus->errors = 0U;
    bus->lock_timeouts = 0U;
}

bool hub_stm32_uart_write(HubStm32Port *port, const uint8_t *data,
                          size_t length, uint32_t timeout_ms) {
    if (!port || !data || !length || length > HUB_TELEMETRY_BUFFER_SIZE) return false;
    uint32_t submitted = hub_stm32_dwt_cycles();
#if HUB_UART_DMA
    (void)timeout_ms;
    taskENTER_CRITICAL();
    if (running && (failed ||
        hub_stm32_cycles_to_us(hub_stm32_dwt_cycles() - started_at) > 300000U)) {
        /* Keep ownership until hardware has stopped reading the buffer. */
        failed = true;
        taskEXIT_CRITICAL();
        if (HAL_UART_AbortTransmit(tx_uart) != HAL_OK) {
            hub_bench.tx_drops++;
            return false;
        }
        taskENTER_CRITICAL();
        record_tx(hub_tx_head(&queue)->submitted, started_at, false);
        hub_tx_pop(&queue);
        running = failed = false;
        pump();
    }
    HubTxFrame *frame = hub_tx_tail(&queue);
    taskEXIT_CRITICAL();
    if (!frame) {
        taskENTER_CRITICAL();
        hub_bench.tx_drops++;
        taskEXIT_CRITICAL();
        return false;
    }
    memcpy(frame->bytes, data, length);
    frame->length = (uint16_t)length;
    frame->submitted = submitted;
    taskENTER_CRITICAL();
    queue.count++;
    if (queue.count > hub_bench.tx_peak) hub_bench.tx_peak = queue.count;
    pump();
    bool accepted = running;
    taskEXIT_CRITICAL();
    return accepted;
#else
    hub_bench.tx_peak = 1U;
    bool ok = HAL_UART_Transmit(port->uart, (uint8_t *)data, (uint16_t)length,
                                timeout_ms) == HAL_OK;
    record_tx(submitted, submitted, ok);
    return ok;
#endif
}

void hub_stm32_watchdog_feed(HubStm32Port *port) {
    if (port != NULL && port->watchdog != NULL &&
        port->watchdog->Instance == IWDG) {
        (void)HAL_IWDG_Refresh(port->watchdog);
    }
}

void hub_stm32_dwt_init(void) {
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

uint32_t hub_stm32_dwt_cycles(void) {
    return DWT->CYCCNT;
}

uint32_t hub_stm32_cycles_to_us(uint32_t cycles) {
    const uint32_t cycles_per_us = SystemCoreClock / 1000000U;
    return cycles_per_us == 0U ? 0U : cycles / cycles_per_us;
}

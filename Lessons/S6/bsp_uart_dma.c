#include "bsp_uart_dma.h"
#include "ring_buffer.h"
#include "app_shared.h"

UART_HandleTypeDef g_uart_handle;
DMA_HandleTypeDef g_uart_rx_dma_handle;
volatile uint32_t g_uart_rx_drop_count = 0U;
volatile uint32_t g_uart_error_count = 0U;

static uint8_t s_dma_buffer[BSP_UART_RX_DMA_SIZE];
static uint8_t s_ring_storage[BSP_UART_RING_SIZE];
static RingBuffer_t s_rx_ring;
static uint16_t s_dma_read_position = 0U;

/** @brief IRQs use the same preemption priority, so this producer is serialized. */
static void BSP_UART_CopyReceivedBytes(void)
{
    uint16_t position = (uint16_t)(BSP_UART_RX_DMA_SIZE -
                                   __HAL_DMA_GET_COUNTER(&g_uart_rx_dma_handle));
    BaseType_t task_woken = pdFALSE;

    position = (uint16_t)(position % BSP_UART_RX_DMA_SIZE);
    while (s_dma_read_position != position)
    {
        if (RingBuffer_Write(&s_rx_ring, s_dma_buffer[s_dma_read_position]) == 0U)
        {
            ++g_uart_rx_drop_count;
        }
        s_dma_read_position = (uint16_t)((s_dma_read_position + 1U) % BSP_UART_RX_DMA_SIZE);
    }
    if ((g_uart_task_handle != NULL) &&
        (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING))
    {
        vTaskNotifyGiveFromISR(g_uart_task_handle, &task_woken);
        portYIELD_FROM_ISR(task_woken);
    }
}

void HAL_UART_MspInit(UART_HandleTypeDef *p_uart)
{
    GPIO_InitTypeDef gpio = {0};

    if ((p_uart == NULL) || (p_uart->Instance != USART1)) { return; }
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();
    gpio.Pin = GPIO_PIN_9;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &gpio);
    gpio.Pin = GPIO_PIN_10;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);

    g_uart_rx_dma_handle.Instance = DMA1_Channel5;
    g_uart_rx_dma_handle.Init.Direction = DMA_PERIPH_TO_MEMORY;
    g_uart_rx_dma_handle.Init.PeriphInc = DMA_PINC_DISABLE;
    g_uart_rx_dma_handle.Init.MemInc = DMA_MINC_ENABLE;
    g_uart_rx_dma_handle.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    g_uart_rx_dma_handle.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    g_uart_rx_dma_handle.Init.Mode = DMA_CIRCULAR;
    g_uart_rx_dma_handle.Init.Priority = DMA_PRIORITY_HIGH;
    if (HAL_DMA_Init(&g_uart_rx_dma_handle) != HAL_OK) { Error_Handler(); }
    __HAL_LINKDMA(p_uart, hdmarx, g_uart_rx_dma_handle);
    HAL_NVIC_SetPriority(DMA1_Channel5_IRQn, 6U, 0U);
    HAL_NVIC_EnableIRQ(DMA1_Channel5_IRQn);
    HAL_NVIC_SetPriority(USART1_IRQn, 6U, 0U);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
}

void BSP_UART_Init(uint32_t baud_rate)
{
    RingBuffer_Init(&s_rx_ring, s_ring_storage, BSP_UART_RING_SIZE);
    s_dma_read_position = 0U;
    g_uart_handle.Instance = USART1;
    g_uart_handle.Init.BaudRate = baud_rate;
    g_uart_handle.Init.WordLength = UART_WORDLENGTH_8B;
    g_uart_handle.Init.StopBits = UART_STOPBITS_1;
    g_uart_handle.Init.Parity = UART_PARITY_NONE;
    g_uart_handle.Init.Mode = UART_MODE_TX_RX;
    g_uart_handle.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    g_uart_handle.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&g_uart_handle) != HAL_OK) { Error_Handler(); }
    if (HAL_UART_Receive_DMA(&g_uart_handle, s_dma_buffer, BSP_UART_RX_DMA_SIZE) != HAL_OK)
    {
        Error_Handler();
    }
    __HAL_UART_ENABLE_IT(&g_uart_handle, UART_IT_IDLE);
}

uint8_t BSP_UART_Send(const uint8_t *p_data, uint16_t length)
{
    if ((p_data == NULL) || (length == 0U)) { return 0U; }
    return (HAL_UART_Transmit(&g_uart_handle, (uint8_t *)p_data, length, 100U) == HAL_OK) ? 1U : 0U;
}

uint16_t BSP_UART_ReadBytes(uint8_t *p_data, uint16_t capacity)
{
    uint16_t length = 0U;
    if (p_data == NULL) { return 0U; }
    while ((length < capacity) && (RingBuffer_Read(&s_rx_ring, &p_data[length]) != 0U))
    {
        ++length;
    }
    return length;
}

void BSP_UART_IRQHandler(void)
{
    if ((__HAL_UART_GET_FLAG(&g_uart_handle, UART_FLAG_IDLE) != RESET) &&
        (__HAL_UART_GET_IT_SOURCE(&g_uart_handle, UART_IT_IDLE) != RESET))
    {
        __HAL_UART_CLEAR_IDLEFLAG(&g_uart_handle);
        BSP_UART_CopyReceivedBytes();
    }
    HAL_UART_IRQHandler(&g_uart_handle);
}

void HAL_UART_RxHalfCpltCallback(UART_HandleTypeDef *p_uart)
{
    if (p_uart->Instance == USART1) { BSP_UART_CopyReceivedBytes(); }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *p_uart)
{
    if (p_uart->Instance == USART1) { BSP_UART_CopyReceivedBytes(); }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *p_uart)
{
    if (p_uart->Instance == USART1) { ++g_uart_error_count; }
    /* Stop the test and reinitialize in task context after a receive error. */
}

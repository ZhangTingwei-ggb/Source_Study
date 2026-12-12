#ifndef SOURCE_STUDY_BSP_UART_DMA_H
#define SOURCE_STUDY_BSP_UART_DMA_H

#include "main.h"

#define BSP_UART_RX_DMA_SIZE  256U
#define BSP_UART_RING_SIZE    512U

extern UART_HandleTypeDef g_uart_handle;
extern DMA_HandleTypeDef g_uart_rx_dma_handle;
extern volatile uint32_t g_uart_rx_drop_count;
extern volatile uint32_t g_uart_error_count;

void BSP_UART_Init(uint32_t baud_rate);
/** @return One if all bytes were transmitted, zero on failure. Single sender. */
uint8_t BSP_UART_Send(const uint8_t *p_data, uint16_t length);
uint16_t BSP_UART_ReadBytes(uint8_t *p_data, uint16_t capacity);
/** @brief Handle IDLE and HAL UART interrupts from USART1_IRQHandler. */
void BSP_UART_IRQHandler(void);

#endif /* SOURCE_STUDY_BSP_UART_DMA_H */

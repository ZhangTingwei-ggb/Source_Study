#include "app_shared.h"
#include "bsp_uart_dma.h"

void App_UartTask(void *p_argument)
{
    uint8_t received[64];
    SensorData_t sample;

    (void)p_argument;
    for (;;)
    {
        uint16_t length;
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20U));
        while (xQueueReceive(g_uart_queue, &sample, 0U) == pdPASS) { }
        do
        {
            length = BSP_UART_ReadBytes(received, sizeof(received));
            if ((length != 0U) && (BSP_UART_Send(received, length) == 0U))
            {
                ++g_uart_error_count;
            }
        } while (length != 0U);
    }
}

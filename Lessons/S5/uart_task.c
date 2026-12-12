#include "app_shared.h"

void App_UartTask(void *p_argument)
{
    SensorData_t sample;

    (void)p_argument;
    for (;;)
    {
        /* S5 has no UART hardware yet; consume samples without busy polling. */
        (void)xQueueReceive(g_uart_queue, &sample, pdMS_TO_TICKS(20U));
    }
}

#include "app_shared.h"
#include "bsp_uart_dma.h"
#include "custom_protocol.h"

void App_UartTask(void *p_argument)
{
    CProto_Parser_t parser;
    SensorData_t sample;
    uint8_t received[64];
    uint8_t response[96];
    TickType_t last_byte_tick = 0U;

    (void)p_argument;
    CProto_ParserInit(&parser);
    for (;;)
    {
        uint16_t length;
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20U));
        if ((CProto_InFrame(&parser) != 0U) &&
            ((TickType_t)(xTaskGetTickCount() - last_byte_tick) >= pdMS_TO_TICKS(200U)))
        {
            CProto_ParserInit(&parser);
        }
        do
        {
            length = BSP_UART_ReadBytes(received, sizeof(received));
            for (uint16_t index = 0U; index < length; ++index)
            {
                uint16_t reply_length = CProto_ParseByte(&parser, received[index],
                                                          response, sizeof(response));
                last_byte_tick = xTaskGetTickCount();
                if ((reply_length != 0U) && (BSP_UART_Send(response, reply_length) == 0U))
                {
                    ++g_uart_error_count;
                }
            }
        } while (length != 0U);
        while (xQueueReceive(g_uart_queue, &sample, 0U) == pdPASS)
        {
            length = CProto_BuildUpload(&sample, response, sizeof(response));
            if ((length != 0U) && (BSP_UART_Send(response, length) == 0U))
            {
                ++g_uart_error_count;
            }
        }
    }
}

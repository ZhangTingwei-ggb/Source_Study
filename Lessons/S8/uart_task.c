#include "app_shared.h"
#include "bsp_uart_dma.h"
#include "custom_protocol.h"
#include "modbus_rtu.h"

/* 0: shared-port demonstration; 1: custom protocol; 2: Modbus only. */
#ifndef APP_UART_MODE
#define APP_UART_MODE 2
#endif

void App_UartTask(void *p_argument)
{
    uint8_t received[64];
    uint8_t response[96];
    uint8_t frame[96];
    uint16_t frame_length = 0U;
    uint8_t overflow = 0U;
    TickType_t last_byte_tick = 0U;
    SensorData_t sample;

    (void)p_argument;
    for (;;)
    {
        uint16_t length;
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1U));
        do
        {
            length = BSP_UART_ReadBytes(received, sizeof(received));
            for (uint16_t index = 0U; index < length; ++index)
            {
                last_byte_tick = xTaskGetTickCount();
                if ((overflow == 0U) && (frame_length < sizeof(frame)))
                {
                    frame[frame_length++] = received[index];
                }
                else { overflow = 1U; }
            }
        } while (length != 0U);

        /* This task-time delimiter requires a host gap greater than 10 ms. */
        if (((frame_length != 0U) || (overflow != 0U)) &&
            ((TickType_t)(xTaskGetTickCount() - last_byte_tick) >= pdMS_TO_TICKS(10U)))
        {
            uint16_t reply_length = 0U;
            if (overflow == 0U)
            {
                if ((APP_UART_MODE != 2) && (frame[0] == CPROTO_HEAD))
                {
                    CProto_Parser_t parser;
                    CProto_ParserInit(&parser);
                    for (uint16_t index = 0U; index < frame_length; ++index)
                    {
                        reply_length = CProto_ParseByte(&parser, frame[index], response, sizeof(response));
                        if (reply_length != 0U)
                        {
                            if (BSP_UART_Send(response, reply_length) == 0U) { ++g_uart_error_count; }
                        }
                    }
                    reply_length = 0U;
                }
                else if (APP_UART_MODE != 1)
                {
                    reply_length = Modbus_Process(frame, frame_length, response, sizeof(response));
                }
            }
            if ((reply_length != 0U) && (BSP_UART_Send(response, reply_length) == 0U))
            {
                ++g_uart_error_count;
            }
            frame_length = 0U;
            overflow = 0U;
        }
        while (xQueueReceive(g_uart_queue, &sample, 0U) == pdPASS)
        {
            /* Unsolicited uploads are disabled during Modbus master/slave tests. */
            if ((APP_UART_MODE == 1) && (frame_length == 0U))
            {
                length = CProto_BuildUpload(&sample, response, sizeof(response));
                if ((length != 0U) && (BSP_UART_Send(response, length) == 0U))
                {
                    ++g_uart_error_count;
                }
            }
        }
    }
}

#include "custom_protocol.h"
#include "crc16.h"
#include "param_storage.h"
#include <string.h>

uint16_t CProto_BuildFrame(uint8_t device_id, uint8_t command,
                           const uint8_t *p_data, uint8_t length,
                           uint8_t *p_output, uint16_t capacity)
{
    uint16_t total = (uint16_t)(length + 6U);
    uint16_t crc;

    if ((p_output == NULL) || (length > CPROTO_MAX_DATA) || (total > capacity) ||
        ((length != 0U) && (p_data == NULL)))
    {
        return 0U;
    }
    p_output[0] = CPROTO_HEAD;
    p_output[1] = device_id;
    p_output[2] = command;
    p_output[3] = length;
    if (length != 0U) { memcpy(&p_output[4], p_data, length); }
    crc = CRC16_Modbus(&p_output[1], (uint32_t)length + 3U);
    p_output[4U + length] = (uint8_t)crc;
    p_output[5U + length] = (uint8_t)(crc >> 8U);
    return total;
}

uint16_t CProto_BuildUpload(const SensorData_t *p_sample,
                            uint8_t *p_output, uint16_t capacity)
{
    float values[3];
    uint8_t payload[12];

    _Static_assert(sizeof(float) == 4U, "The wire format requires 32-bit floats");
    if ((p_sample == NULL) || (p_sample->valid == 0U) || (p_sample->adc_valid == 0U))
    {
        return 0U;
    }
    /* This lesson targets the little-endian STM32 ARM GCC IEEE-754 ABI. */
    values[0] = (float)p_sample->temp_x10 / 10.0f;
    values[1] = (float)p_sample->humi_x10 / 10.0f;
    values[2] = (float)p_sample->volt_mv / 1000.0f;
    memcpy(payload, values, sizeof(payload));
    return CProto_BuildFrame(Param_GetDevId(), CPROTO_CMD_UPLOAD, payload,
                             sizeof(payload), p_output, capacity);
}

void CProto_ParserInit(CProto_Parser_t *p_parser)
{
    p_parser->length = 0U;
    p_parser->expected_length = 0U;
}

uint8_t CProto_InFrame(const CProto_Parser_t *p_parser)
{
    return (p_parser->length != 0U) ? 1U : 0U;
}

static uint16_t CProto_HandleFrame(const uint8_t *p_frame,
                                   uint8_t *p_response, uint16_t capacity)
{
    uint8_t length = p_frame[3];
    uint16_t received_crc = (uint16_t)(p_frame[4U + length] |
                                      ((uint16_t)p_frame[5U + length] << 8U));

    if ((p_frame[1] != Param_GetDevId()) ||
        (CRC16_Modbus(&p_frame[1], (uint32_t)length + 3U) != received_crc))
    {
        return 0U;
    }
    if ((p_frame[2] == CPROTO_CMD_SET) && (length == 3U))
    {
        Param_Config_t config;
        Param_GetConfig(&config);
        config.period_ms = (uint16_t)(p_frame[4] | ((uint16_t)p_frame[5] << 8U));
        config.device_id = p_frame[6];
        /* Validate and commit the entire request as one configuration. */
        (void)Param_SetConfig(&config);
        return 0U;
    }
    if ((p_frame[2] == CPROTO_CMD_QUERY) && (length == 0U))
    {
        uint8_t info[3] = {(uint8_t)CPROTO_FW_VERSION,
                           (uint8_t)(CPROTO_FW_VERSION >> 8U), Param_GetDevId()};
        return CProto_BuildFrame(p_frame[1], CPROTO_CMD_QUERY, info,
                                 sizeof(info), p_response, capacity);
    }
    return 0U;
}

uint16_t CProto_ParseByte(CProto_Parser_t *p_parser, uint8_t value,
                          uint8_t *p_response, uint16_t capacity)
{
    uint16_t response_length;

    if (p_parser == NULL) { return 0U; }
    if (p_parser->length == 0U)
    {
        if (value != CPROTO_HEAD) { return 0U; }
    }
    if (p_parser->length >= sizeof(p_parser->buffer))
    {
        CProto_ParserInit(p_parser);
        return 0U;
    }
    p_parser->buffer[p_parser->length++] = value;
    if (p_parser->length == 4U)
    {
        if (value > CPROTO_MAX_DATA)
        {
            CProto_ParserInit(p_parser);
            return 0U;
        }
        p_parser->expected_length = (uint8_t)(value + 6U);
    }
    if ((p_parser->expected_length == 0U) ||
        (p_parser->length != p_parser->expected_length))
    {
        return 0U;
    }
    response_length = CProto_HandleFrame(p_parser->buffer, p_response, capacity);
    CProto_ParserInit(p_parser);
    return response_length;
}

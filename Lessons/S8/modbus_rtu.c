#include "modbus_rtu.h"
#include "app_shared.h"
#include "crc16.h"
#include "param_storage.h"
#include <string.h>

#define MODBUS_REGISTER_COUNT  3U
#define MODBUS_COIL_COUNT      2U

static uint16_t Modbus_GetU16(const uint8_t *p_data)
{
    return (uint16_t)(((uint16_t)p_data[0] << 8U) | p_data[1]);
}

static void Modbus_PutU16(uint8_t *p_data, uint16_t value)
{
    p_data[0] = (uint8_t)(value >> 8U);
    p_data[1] = (uint8_t)value;
}

static uint16_t Modbus_Finish(uint8_t *p_response, uint16_t body_length)
{
    uint16_t crc = CRC16_Modbus(p_response, body_length);
    p_response[body_length] = (uint8_t)crc;
    p_response[body_length + 1U] = (uint8_t)(crc >> 8U);
    return (uint16_t)(body_length + 2U);
}

static uint16_t Modbus_Exception(uint8_t address, uint8_t function, uint8_t code,
                                 uint8_t *p_response)
{
    if (address == 0U) { return 0U; }
    p_response[0] = address;
    p_response[1] = (uint8_t)(function | 0x80U);
    p_response[2] = code;
    return Modbus_Finish(p_response, 3U);
}

static uint16_t Modbus_ReadHolding(const Param_Config_t *p_config, uint16_t address)
{
    if (address == 0U) { return p_config->period_ms; }
    if (address == 1U) { return p_config->device_id; }
    return p_config->modbus_address;
}

static uint8_t Modbus_SetHolding(Param_Config_t *p_config, uint16_t address, uint16_t value)
{
    if (address == 0U) { p_config->period_ms = value; }
    else if (address == 1U)
    {
        if (value > 254U) { return 0U; }
        p_config->device_id = (uint8_t)value;
    }
    else
    {
        if (value > 247U) { return 0U; }
        p_config->modbus_address = (uint8_t)value;
    }
    return Param_IsValid(p_config);
}

static uint8_t Modbus_ReadCoil(uint16_t address)
{
    GPIO_TypeDef *p_port = (address == 0U) ? LED0_GPIO_Port : LED1_GPIO_Port;
    uint16_t pin = (address == 0U) ? LED0_Pin : LED1_Pin;
    return (HAL_GPIO_ReadPin(p_port, pin) == GPIO_PIN_SET) ? 1U : 0U;
}

static void Modbus_WriteCoil(uint16_t address, uint8_t enabled)
{
    GPIO_TypeDef *p_port = (address == 0U) ? LED0_GPIO_Port : LED1_GPIO_Port;
    uint16_t pin = (address == 0U) ? LED0_Pin : LED1_Pin;
    HAL_GPIO_WritePin(p_port, pin, (enabled != 0U) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

uint16_t Modbus_Process(const uint8_t *p_request, uint16_t request_length,
                        uint8_t *p_response, uint16_t capacity)
{
    uint8_t address;
    uint8_t function;
    uint16_t body_length;
    uint16_t start;
    uint16_t count;
    Param_Config_t config;

    if ((p_request == NULL) || (p_response == NULL) ||
        (request_length < 4U) || (capacity < 8U)) { return 0U; }
    body_length = (uint16_t)(request_length - 2U);
    if (CRC16_Modbus(p_request, body_length) !=
        (uint16_t)(p_request[body_length] | ((uint16_t)p_request[body_length + 1U] << 8U)))
    {
        return 0U;
    }
    address = p_request[0];
    function = p_request[1];
    Param_GetConfig(&config);
    if ((address != 0U) && (address != config.modbus_address)) { return 0U; }
    /* Broadcast requests may execute writes, but never reads or replies. */
    if ((address == 0U) && (function != 0x05U) && (function != 0x06U) &&
        (function != 0x0FU) && (function != 0x10U)) { return 0U; }
    if ((function != 0x01U) && (function != 0x03U) && (function != 0x04U) &&
        (function != 0x05U) && (function != 0x06U) && (function != 0x0FU) &&
        (function != 0x10U))
    {
        return Modbus_Exception(address, function, 0x01U, p_response);
    }
    if (body_length < 6U)
    {
        return Modbus_Exception(address, function, 0x03U, p_response);
    }
    start = Modbus_GetU16(&p_request[2]);
    count = Modbus_GetU16(&p_request[4]);

    if ((function == 0x03U) || (function == 0x04U) || (function == 0x01U))
    {
        SensorData_t sample;
        uint16_t limit = (function == 0x01U) ? MODBUS_COIL_COUNT : MODBUS_REGISTER_COUNT;
        uint16_t data_bytes = (function == 0x01U) ? 1U : (uint16_t)(count * 2U);

        if (body_length != 6U) { return Modbus_Exception(address, function, 0x03U, p_response); }
        if ((count == 0U) || (start >= limit) || (count > limit - start))
        {
            return Modbus_Exception(address, function, 0x02U, p_response);
        }
        if (capacity < (uint16_t)(5U + data_bytes)) { return 0U; }
        p_response[0] = address;
        p_response[1] = function;
        p_response[2] = (uint8_t)data_bytes;
        if (function == 0x01U)
        {
            p_response[3] = 0U;
            for (uint16_t index = 0U; index < count; ++index)
            {
                p_response[3] |= (uint8_t)(Modbus_ReadCoil((uint16_t)(start + index)) << index);
            }
        }
        else
        {
            App_GetLatestSample(&sample);
            for (uint16_t index = 0U; index < count; ++index)
            {
                uint16_t reg = (uint16_t)(start + index);
                uint16_t value = Modbus_ReadHolding(&config, reg);
                if (function == 0x04U)
                {
                    value = (reg == 0U) ? (uint16_t)sample.temp_x10 :
                            (reg == 1U) ? sample.humi_x10 : sample.volt_mv;
                }
                Modbus_PutU16(&p_response[3U + index * 2U], value);
            }
        }
        return Modbus_Finish(p_response, (uint16_t)(3U + data_bytes));
    }
    if ((function == 0x05U) || (function == 0x06U))
    {
        uint16_t limit = (function == 0x05U) ? MODBUS_COIL_COUNT : MODBUS_REGISTER_COUNT;
        if (body_length != 6U) { return Modbus_Exception(address, function, 0x03U, p_response); }
        if (start >= limit) { return Modbus_Exception(address, function, 0x02U, p_response); }
        if (function == 0x05U)
        {
            if ((count != 0xFF00U) && (count != 0U))
            {
                return Modbus_Exception(address, function, 0x03U, p_response);
            }
            Modbus_WriteCoil(start, (count != 0U) ? 1U : 0U);
        }
        else
        {
            if (Modbus_SetHolding(&config, start, count) == 0U)
            {
                return Modbus_Exception(address, function, 0x03U, p_response);
            }
            if (Param_SetConfig(&config) == 0U)
            {
                return Modbus_Exception(address, function, 0x04U, p_response);
            }
        }
        if (address == 0U) { return 0U; }
        memcpy(p_response, p_request, 6U);
        return Modbus_Finish(p_response, 6U);
    }
    if ((function == 0x0FU) || (function == 0x10U))
    {
        uint16_t limit = (function == 0x0FU) ? MODBUS_COIL_COUNT : MODBUS_REGISTER_COUNT;
        uint16_t expected_bytes;

        if (body_length < 7U) { return Modbus_Exception(address, function, 0x03U, p_response); }
        if ((count == 0U) || (start >= limit) || (count > limit - start))
        {
            return Modbus_Exception(address, function, 0x02U, p_response);
        }
        expected_bytes = (function == 0x0FU) ? (uint16_t)((count + 7U) / 8U) : (uint16_t)(count * 2U);
        if ((p_request[6] != expected_bytes) || (body_length != (uint16_t)(7U + expected_bytes)))
        {
            return Modbus_Exception(address, function, 0x03U, p_response);
        }
        if (function == 0x10U)
        {
            /* Validate every value in a local copy before committing any change. */
            for (uint16_t index = 0U; index < count; ++index)
            {
                if (Modbus_SetHolding(&config, (uint16_t)(start + index),
                                      Modbus_GetU16(&p_request[7U + index * 2U])) == 0U)
                {
                    return Modbus_Exception(address, function, 0x03U, p_response);
                }
            }
            if (Param_SetConfig(&config) == 0U)
            {
                return Modbus_Exception(address, function, 0x04U, p_response);
            }
        }
        else
        {
            for (uint16_t index = 0U; index < count; ++index)
            {
                Modbus_WriteCoil((uint16_t)(start + index),
                                 (uint8_t)((p_request[7U + index / 8U] >> (index % 8U)) & 1U));
            }
        }
        if (address == 0U) { return 0U; }
        memcpy(p_response, p_request, 6U);
        return Modbus_Finish(p_response, 6U);
    }
    return Modbus_Exception(address, function, 0x01U, p_response);
}

#include "crc16.h"

uint16_t CRC16_Modbus(const uint8_t *p_data, uint32_t length)
{
    uint16_t crc = 0xFFFFU;

    for (uint32_t index = 0U; index < length; ++index)
    {
        crc ^= p_data[index];
        for (uint8_t bit = 0U; bit < 8U; ++bit)
        {
            crc = ((crc & 1U) != 0U) ? (uint16_t)((crc >> 1U) ^ 0xA001U)
                                     : (uint16_t)(crc >> 1U);
        }
    }
    return crc;
}

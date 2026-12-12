#ifndef SOURCE_STUDY_CRC16_H
#define SOURCE_STUDY_CRC16_H

#include <stdint.h>

/** @brief CRC16-MODBUS: initial 0xFFFF, reflected polynomial 0xA001. */
uint16_t CRC16_Modbus(const uint8_t *p_data, uint32_t length);

#endif /* SOURCE_STUDY_CRC16_H */

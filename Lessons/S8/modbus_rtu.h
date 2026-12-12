#ifndef SOURCE_STUDY_MODBUS_RTU_H
#define SOURCE_STUDY_MODBUS_RTU_H

#include <stdint.h>

/** @brief Process one complete RTU ADU. Returns zero for silent discard/broadcast. */
uint16_t Modbus_Process(const uint8_t *p_request, uint16_t request_length,
                        uint8_t *p_response, uint16_t capacity);

#endif /* SOURCE_STUDY_MODBUS_RTU_H */

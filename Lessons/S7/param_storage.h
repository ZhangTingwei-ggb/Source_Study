#ifndef SOURCE_STUDY_PARAM_STORAGE_H
#define SOURCE_STUDY_PARAM_STORAGE_H

#include <stdint.h>

#define PARAM_DEFAULT_PERIOD_MS  2000U
#define PARAM_PERIOD_MIN_MS      1000U
#define PARAM_PERIOD_MAX_MS      60000U
#define PARAM_CUSTOM_HEAD        0xAAU

typedef struct
{
    uint16_t period_ms;
    uint8_t device_id;
    uint8_t modbus_address;
} Param_Config_t;

void Param_Load(void);
void Param_GetConfig(Param_Config_t *p_config);
uint8_t Param_IsValid(const Param_Config_t *p_config);
/** @return One if accepted; the S9 implementation also requires verified storage. */
uint8_t Param_SetConfig(const Param_Config_t *p_config);
uint8_t Param_GetDevId(void);
uint8_t Param_GetModbusAddr(void);
uint16_t Param_GetPeriodMs(void);

#endif /* SOURCE_STUDY_PARAM_STORAGE_H */

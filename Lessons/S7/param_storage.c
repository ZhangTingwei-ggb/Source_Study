/** @brief S7/S8 RAM parameters; replace this file with the S9 implementation. */
#include "param_storage.h"
#include "main.h"

static Param_Config_t s_config = {PARAM_DEFAULT_PERIOD_MS, 1U, 1U};

void Param_Load(void)
{
    s_config.period_ms = PARAM_DEFAULT_PERIOD_MS;
    s_config.device_id = 1U;
    s_config.modbus_address = 1U;
}

uint8_t Param_IsValid(const Param_Config_t *p_config)
{
    return ((p_config != NULL) && (p_config->period_ms >= PARAM_PERIOD_MIN_MS) &&
            (p_config->period_ms <= PARAM_PERIOD_MAX_MS) &&
            (p_config->device_id >= 1U) && (p_config->device_id <= 254U) &&
            (p_config->modbus_address >= 1U) && (p_config->modbus_address <= 247U) &&
            (p_config->modbus_address != PARAM_CUSTOM_HEAD)) ? 1U : 0U;
}

void Param_GetConfig(Param_Config_t *p_config)
{
    uint32_t previous_mask;
    if (p_config == NULL) { return; }
    previous_mask = __get_PRIMASK();
    __disable_irq();
    *p_config = s_config;
    __set_PRIMASK(previous_mask);
}

uint8_t Param_SetConfig(const Param_Config_t *p_config)
{
    uint32_t previous_mask;
    if (Param_IsValid(p_config) == 0U) { return 0U; }
    previous_mask = __get_PRIMASK();
    __disable_irq();
    s_config = *p_config;
    __set_PRIMASK(previous_mask);
    return 1U;
}

uint8_t Param_GetDevId(void)
{
    Param_Config_t config;
    Param_GetConfig(&config);
    return config.device_id;
}

uint8_t Param_GetModbusAddr(void)
{
    Param_Config_t config;
    Param_GetConfig(&config);
    return config.modbus_address;
}

uint16_t Param_GetPeriodMs(void)
{
    Param_Config_t config;
    Param_GetConfig(&config);
    return config.period_ms;
}

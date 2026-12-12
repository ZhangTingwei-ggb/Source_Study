/** @brief Persistent replacement for S7 param_storage.c; keep the S7 header. */
#include "param_storage.h"
#include "bsp_flash.h"
#include "crc16.h"
#include <string.h>

#define PARAM_RECORD_SIZE  10U
#define PARAM_BODY_SIZE    8U

static Param_Config_t s_config = {PARAM_DEFAULT_PERIOD_MS, 1U, 1U};

uint8_t Param_IsValid(const Param_Config_t *p_config)
{
    return ((p_config != NULL) && (p_config->period_ms >= PARAM_PERIOD_MIN_MS) &&
            (p_config->period_ms <= PARAM_PERIOD_MAX_MS) &&
            (p_config->device_id >= 1U) && (p_config->device_id <= 254U) &&
            (p_config->modbus_address >= 1U) && (p_config->modbus_address <= 247U) &&
            (p_config->modbus_address != PARAM_CUSTOM_HEAD)) ? 1U : 0U;
}

static void Param_Encode(const Param_Config_t *p_config, uint8_t *p_record)
{
    uint16_t crc;
    /* Explicit bytes avoid structure padding and CRC self-inclusion. */
    p_record[0] = 'P'; p_record[1] = 'R'; p_record[2] = 'M'; p_record[3] = 'T';
    p_record[4] = p_config->device_id;
    p_record[5] = p_config->modbus_address;
    p_record[6] = (uint8_t)p_config->period_ms;
    p_record[7] = (uint8_t)(p_config->period_ms >> 8U);
    crc = CRC16_Modbus(p_record, PARAM_BODY_SIZE);
    p_record[8] = (uint8_t)crc;
    p_record[9] = (uint8_t)(crc >> 8U);
}

static uint8_t Param_Decode(const uint8_t *p_record, Param_Config_t *p_config)
{
    uint16_t crc = (uint16_t)(p_record[8] | ((uint16_t)p_record[9] << 8U));
    if ((memcmp(p_record, "PRMT", 4U) != 0) ||
        (CRC16_Modbus(p_record, PARAM_BODY_SIZE) != crc)) { return 0U; }
    p_config->device_id = p_record[4];
    p_config->modbus_address = p_record[5];
    p_config->period_ms = (uint16_t)(p_record[6] | ((uint16_t)p_record[7] << 8U));
    return Param_IsValid(p_config);
}

static void Param_Publish(const Param_Config_t *p_config)
{
    uint32_t previous_mask = __get_PRIMASK();
    __disable_irq();
    s_config = *p_config;
    __set_PRIMASK(previous_mask);
}

void Param_Load(void)
{
    uint8_t record[PARAM_RECORD_SIZE];
    Param_Config_t config = {PARAM_DEFAULT_PERIOD_MS, 1U, 1U};
    Param_Config_t decoded;

    if ((BSP_Flash_Read(PARAM_FLASH_ADDRESS, record, sizeof(record)) != 0U) &&
        (Param_Decode(record, &decoded) != 0U)) { config = decoded; }
    Param_Publish(&config);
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
    uint8_t record[PARAM_RECORD_SIZE];
    uint8_t readback[PARAM_RECORD_SIZE];
    uint16_t halfwords[PARAM_RECORD_SIZE / 2U];
    Param_Config_t current;

    if (Param_IsValid(p_config) == 0U) { return 0U; }
    Param_GetConfig(&current);
    if ((current.period_ms == p_config->period_ms) &&
        (current.device_id == p_config->device_id) &&
        (current.modbus_address == p_config->modbus_address)) { return 1U; }
    Param_Encode(p_config, record);
    for (uint32_t index = 0U; index < PARAM_RECORD_SIZE / 2U; ++index)
    {
        halfwords[index] = (uint16_t)(record[index * 2U] |
                                      ((uint16_t)record[index * 2U + 1U] << 8U));
    }
    /* The UART task is the sole writer. Do not disable IRQs during Flash HAL calls. */
    if ((BSP_Flash_EraseParamPage() == 0U) ||
        (BSP_Flash_WriteHalfwords(PARAM_FLASH_ADDRESS, halfwords, PARAM_RECORD_SIZE / 2U) == 0U) ||
        (BSP_Flash_Read(PARAM_FLASH_ADDRESS, readback, sizeof(readback)) == 0U) ||
        (memcmp(record, readback, sizeof(record)) != 0)) { return 0U; }
    Param_Publish(p_config);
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

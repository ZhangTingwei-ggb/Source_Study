#include "bsp_flash.h"

static uint8_t BSP_Flash_IsParamRange(uint32_t address, uint32_t length)
{
    uint32_t end = PARAM_FLASH_ADDRESS + PARAM_FLASH_PAGE_SIZE;
    return ((address >= PARAM_FLASH_ADDRESS) && (address <= end) &&
            (length <= end - address)) ? 1U : 0U;
}

uint8_t BSP_Flash_EraseParamPage(void)
{
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t page_error = 0U;
    HAL_StatusTypeDef status;
    HAL_StatusTypeDef lock_status;

    if (HAL_FLASH_Unlock() != HAL_OK) { return 0U; }
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.PageAddress = PARAM_FLASH_ADDRESS;
    erase.NbPages = 1U;
    status = HAL_FLASHEx_Erase(&erase, &page_error);
    lock_status = HAL_FLASH_Lock();
    return ((status == HAL_OK) && (lock_status == HAL_OK)) ? 1U : 0U;
}

uint8_t BSP_Flash_Read(uint32_t address, uint8_t *p_data, uint32_t length)
{
    const uint8_t *p_source = (const uint8_t *)address;
    if ((p_data == NULL) || (BSP_Flash_IsParamRange(address, length) == 0U)) { return 0U; }
    for (uint32_t index = 0U; index < length; ++index) { p_data[index] = p_source[index]; }
    return 1U;
}

uint8_t BSP_Flash_WriteHalfwords(uint32_t address, const uint16_t *p_data, uint32_t count)
{
    HAL_StatusTypeDef status = HAL_OK;
    HAL_StatusTypeDef lock_status;

    if ((p_data == NULL) || ((address & 1U) != 0U) ||
        (count > PARAM_FLASH_PAGE_SIZE / 2U) ||
        (BSP_Flash_IsParamRange(address, count * 2U) == 0U)) { return 0U; }
    if (HAL_FLASH_Unlock() != HAL_OK) { return 0U; }
    for (uint32_t index = 0U; index < count; ++index)
    {
        status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD,
                                   address + index * 2U, p_data[index]);
        if (status != HAL_OK) { break; }
    }
    lock_status = HAL_FLASH_Lock();
    return ((status == HAL_OK) && (lock_status == HAL_OK)) ? 1U : 0U;
}

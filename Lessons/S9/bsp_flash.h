#ifndef SOURCE_STUDY_BSP_FLASH_H
#define SOURCE_STUDY_BSP_FLASH_H

#include "main.h"

#define PARAM_FLASH_ADDRESS    0x0807F800UL
#define PARAM_FLASH_PAGE_SIZE  2048U

uint8_t BSP_Flash_EraseParamPage(void);
uint8_t BSP_Flash_Read(uint32_t address, uint8_t *p_data, uint32_t length);
uint8_t BSP_Flash_WriteHalfwords(uint32_t address, const uint16_t *p_data, uint32_t count);

#endif /* SOURCE_STUDY_BSP_FLASH_H */

#ifndef SOURCE_STUDY_BSP_LOWPOWER_H
#define SOURCE_STUDY_BSP_LOWPOWER_H

#include "main.h"

extern RTC_HandleTypeDef g_rtc_handle;

void BSP_LP_Init(void);
/**
 * @brief Controlled Stop experiment before scheduler/UART/ADC startup.
 * @return Elapsed RTC seconds, or zero for invalid input/early wake/failure.
 * @note This is not a FreeRTOS tickless-idle implementation.
 */
uint32_t BSP_LP_EnterStopSec(uint32_t seconds);

#endif /* SOURCE_STUDY_BSP_LOWPOWER_H */

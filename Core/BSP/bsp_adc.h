#ifndef SOURCE_STUDY_BSP_ADC_H
#define SOURCE_STUDY_BSP_ADC_H

#include "stm32f1xx_hal.h"

#define BSP_ADC_REFERENCE_MV  3300U
#define BSP_ADC_MAX_RAW       4095U

/**
 * @brief Initialize and calibrate ADC1 channel 1 on PA1.
 * @note Call after SystemClock_Config() and before creating the sensor task.
 *       Initialization failures enter Error_Handler(). Repeated calls are harmless.
 */
void BSP_ADC_Init(void);

/**
 * @brief Read one software-triggered conversion from the initialized ADC.
 * @param[out] p_raw Updated only when conversion and stop both succeed.
 * @return HAL_OK, HAL_TIMEOUT, HAL_BUSY, or HAL_ERROR.
 * @note Returns HAL_ERROR for NULL or a missing initialization; use one task only.
 */
HAL_StatusTypeDef BSP_ADC_TryReadRaw(uint16_t *p_raw);

/** @brief Read one sample, or return the last successful value on failure. */
uint16_t BSP_ADC_ReadRaw(void);

/** @brief Convert a 12-bit sample (0..4095) to millivolts using the nominal VDDA. */
uint16_t BSP_ADC_ToMillivolt(uint16_t raw);

#endif /* SOURCE_STUDY_BSP_ADC_H */

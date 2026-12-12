/** @file bsp_adc.c
 *  @brief Single-task ADC1 polling driver for the potentiometer on PA1.
 */
#include "bsp_adc.h"
#include "main.h"

#define BSP_ADC_CONVERSION_TIMEOUT_MS  10U

static ADC_HandleTypeDef s_adc_handle;
static uint16_t s_last_raw = 0U;
static uint8_t s_adc_initialized = 0U;

/** @brief Override the HAL weak callback; its exact name is part of the HAL API. */
void HAL_ADC_MspInit(ADC_HandleTypeDef *p_adc)
{
    GPIO_InitTypeDef gpio = {0};
    RCC_PeriphCLKInitTypeDef clock = {0};

    if ((p_adc == NULL) || (p_adc->Instance != ADC1))
    {
        return;
    }

    /* APB2 is 72 MHz in this project: 72 / 6 = 12 MHz, below the 14 MHz limit. */
    clock.PeriphClockSelection = RCC_PERIPHCLK_ADC;
    clock.AdcClockSelection = RCC_ADCPCLK2_DIV6;
    if (HAL_RCCEx_PeriphCLKConfig(&clock) != HAL_OK)
    {
        Error_Handler();
        return;
    }

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_ADC1_CLK_ENABLE();

    gpio.Pin = GPIO_PIN_1;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);
}

void BSP_ADC_Init(void)
{
    ADC_ChannelConfTypeDef channel = {0};

    if (s_adc_initialized != 0U)
    {
        return;
    }

    s_adc_handle.Instance = ADC1;
    s_adc_handle.Init.ScanConvMode = ADC_SCAN_DISABLE;
    s_adc_handle.Init.ContinuousConvMode = DISABLE;
    s_adc_handle.Init.DiscontinuousConvMode = DISABLE;
    s_adc_handle.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    s_adc_handle.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    s_adc_handle.Init.NbrOfConversion = 1U;
    if (HAL_ADC_Init(&s_adc_handle) != HAL_OK)
    {
        Error_Handler();
        return;
    }

    channel.Channel = ADC_CHANNEL_1;
    channel.Rank = ADC_REGULAR_RANK_1;
    channel.SamplingTime = ADC_SAMPLETIME_55CYCLES_5;
    if (HAL_ADC_ConfigChannel(&s_adc_handle, &channel) != HAL_OK)
    {
        Error_Handler();
        return;
    }

    if (HAL_ADCEx_Calibration_Start(&s_adc_handle) != HAL_OK)
    {
        Error_Handler();
        return;
    }

    s_adc_initialized = 1U;
}

HAL_StatusTypeDef BSP_ADC_TryReadRaw(uint16_t *p_raw)
{
    HAL_StatusTypeDef status;
    HAL_StatusTypeDef stop_status;
    uint16_t raw = 0U;

    /* Guard the handle before HAL can dereference its Instance pointer. */
    if ((p_raw == NULL) || (s_adc_initialized == 0U))
    {
        return HAL_ERROR;
    }

    status = HAL_ADC_Start(&s_adc_handle);
    if (status != HAL_OK)
    {
        return status;
    }

    status = HAL_ADC_PollForConversion(&s_adc_handle, BSP_ADC_CONVERSION_TIMEOUT_MS);
    if (status == HAL_OK)
    {
        raw = (uint16_t)HAL_ADC_GetValue(&s_adc_handle);
    }

    /* Stop even after a polling timeout, but keep the first failure status. */
    stop_status = HAL_ADC_Stop(&s_adc_handle);
    if (status != HAL_OK)
    {
        return status;
    }
    if (stop_status != HAL_OK)
    {
        return stop_status;
    }

    s_last_raw = raw;
    *p_raw = raw;
    return HAL_OK;
}

uint16_t BSP_ADC_ReadRaw(void)
{
    uint16_t raw;

    if (BSP_ADC_TryReadRaw(&raw) == HAL_OK)
    {
        return raw;
    }

    return s_last_raw;
}

uint16_t BSP_ADC_ToMillivolt(uint16_t raw)
{
    /* The 32-bit intermediate avoids overflow in the multiplication. */
    return (uint16_t)(((uint32_t)raw * BSP_ADC_REFERENCE_MV) / BSP_ADC_MAX_RAW);
}

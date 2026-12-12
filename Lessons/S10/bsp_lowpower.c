#include "bsp_lowpower.h"
#include "FreeRTOS.h"
#include "task.h"

RTC_HandleTypeDef g_rtc_handle;
static volatile uint8_t s_alarm_fired = 0U;
static uint8_t s_initialized = 0U;

extern void SystemClock_Config(void);

static uint32_t BSP_LP_ReadSeconds(void)
{
    RTC_TimeTypeDef time = {0};
    if (HAL_RTC_GetTime(&g_rtc_handle, &time, RTC_FORMAT_BIN) != HAL_OK)
    {
        Error_Handler();
    }
    return (uint32_t)time.Hours * 3600U + (uint32_t)time.Minutes * 60U + time.Seconds;
}

void BSP_LP_Init(void)
{
    RCC_OscInitTypeDef oscillator = {0};
    RCC_PeriphCLKInitTypeDef clock = {0};
    RTC_TimeTypeDef time = {0};
    uint32_t rtc_source;

    if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED)
    {
        Error_Handler();
        return;
    }
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_RCC_BKP_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();
    oscillator.OscillatorType = RCC_OSCILLATORTYPE_LSE;
    oscillator.LSEState = RCC_LSE_ON;
    if (HAL_RCC_OscConfig(&oscillator) == HAL_OK) { rtc_source = RCC_RTCCLKSOURCE_LSE; }
    else
    {
        oscillator.OscillatorType = RCC_OSCILLATORTYPE_LSI;
        oscillator.LSIState = RCC_LSI_ON;
        if (HAL_RCC_OscConfig(&oscillator) != HAL_OK) { Error_Handler(); }
        rtc_source = RCC_RTCCLKSOURCE_LSI;
    }
    clock.PeriphClockSelection = RCC_PERIPHCLK_RTC;
    clock.RTCClockSelection = rtc_source;
    if (HAL_RCCEx_PeriphCLKConfig(&clock) != HAL_OK) { Error_Handler(); }
    __HAL_RCC_RTC_ENABLE();
    g_rtc_handle.Instance = RTC;
    g_rtc_handle.Init.AsynchPrediv = RTC_AUTO_1_SECOND;
    g_rtc_handle.Init.OutPut = RTC_OUTPUTSOURCE_NONE;
    if (HAL_RTC_Init(&g_rtc_handle) != HAL_OK) { Error_Handler(); }
    /* Reset the lesson time base; do not use this as a persistent wall clock. */
    if (HAL_RTC_SetTime(&g_rtc_handle, &time, RTC_FORMAT_BIN) != HAL_OK) { Error_Handler(); }
    HAL_NVIC_SetPriority(RTC_Alarm_IRQn, 6U, 0U);
    HAL_NVIC_EnableIRQ(RTC_Alarm_IRQn);
    s_initialized = 1U;
}

uint32_t BSP_LP_EnterStopSec(uint32_t seconds)
{
    RTC_AlarmTypeDef alarm = {0};
    uint32_t start_seconds;
    uint32_t alarm_seconds;
    uint32_t systick_control;
    uint32_t elapsed;

    if ((s_initialized == 0U) || (seconds == 0U) || (seconds > 3600U) ||
        (__get_PRIMASK() != 0U) ||
        (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED)) { return 0U; }
    start_seconds = BSP_LP_ReadSeconds();
    alarm_seconds = (start_seconds + seconds) % 86400U;
    alarm.Alarm = RTC_ALARM_A;
    alarm.AlarmTime.Hours = (uint8_t)(alarm_seconds / 3600U);
    alarm.AlarmTime.Minutes = (uint8_t)((alarm_seconds / 60U) % 60U);
    alarm.AlarmTime.Seconds = (uint8_t)(alarm_seconds % 60U);
    s_alarm_fired = 0U;
    if (HAL_RTC_SetAlarm_IT(&g_rtc_handle, &alarm, RTC_FORMAT_BIN) != HAL_OK) { return 0U; }

    systick_control = SysTick->CTRL;
    __disable_irq();
    HAL_SuspendTick();
    SysTick->CTRL = 0U;
    __HAL_PWR_CLEAR_FLAG(PWR_FLAG_WU);
    __DSB();
    /* An enabled pending IRQ wakes WFI even while PRIMASK defers its handler. */
    HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);

    /* HAL clock waits need a running time base; resume TIM1 before waiting. */
    HAL_ResumeTick();
    __enable_irq();
    SystemClock_Config();
    SysTick->CTRL = systick_control;
    if (HAL_RTC_DeactivateAlarm(&g_rtc_handle, RTC_ALARM_A) != HAL_OK) { return 0U; }
    elapsed = (BSP_LP_ReadSeconds() + 86400U - start_seconds) % 86400U;
    return (s_alarm_fired != 0U) ? elapsed : 0U;
}

void HAL_RTC_AlarmAEventCallback(RTC_HandleTypeDef *p_rtc)
{
    if (p_rtc->Instance == RTC) { s_alarm_fired = 1U; }
}

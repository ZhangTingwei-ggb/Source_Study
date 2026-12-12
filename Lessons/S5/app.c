/** @file app.c
 *  @brief Shared S5-S11 application; STUDY_STAGE enables completed modules.
 */
#include "app_shared.h"
#include "bsp_adc.h"
#include "dht11.h"
#include "lcd.h"
#include <stdio.h>

#if STUDY_STAGE >= 6
#include "bsp_uart_dma.h"
#endif
#if STUDY_STAGE >= 7
#include "param_storage.h"
#endif

#define APP_TASK_STACK_WORDS  256U
#define APP_SENSOR_PRIORITY   3U
#define APP_UART_PRIORITY     4U
#define APP_LCD_PRIORITY      2U
#define APP_SAMPLE_PERIOD_MS  2000U
#define APP_UART_BAUD         115200U
#define APP_UI_X              12U

QueueHandle_t g_display_queue = NULL;
QueueHandle_t g_uart_queue = NULL;
TaskHandle_t g_uart_task_handle = NULL;

static SensorData_t s_latest_sample = {0};
static volatile uint32_t s_uart_drop_count = 0U;

void App_GetLatestSample(SensorData_t *p_sample)
{
    if (p_sample == NULL)
    {
        return;
    }
    taskENTER_CRITICAL();
    *p_sample = s_latest_sample;
    taskEXIT_CRITICAL();
}

static void App_PublishSample(const SensorData_t *p_sample)
{
    taskENTER_CRITICAL();
    s_latest_sample = *p_sample;
    taskEXIT_CRITICAL();

    if (xQueueOverwrite(g_display_queue, p_sample) != pdPASS)
    {
        Error_Handler();
    }
    if (xQueueSend(g_uart_queue, p_sample, 0U) != pdPASS)
    {
        ++s_uart_drop_count;
    }
}

static void App_DrawStaticScreen(void)
{
    LCD_ShowString(APP_UI_X,   8U, "DHT11 MONITOR", LCD_COLOR_TEXT);
    LCD_ShowString(APP_UI_X,  44U, "Temperature", LCD_COLOR_LABEL);
    LCD_ShowString(APP_UI_X, 108U, "Humidity", LCD_COLOR_LABEL);
    LCD_ShowString(APP_UI_X, 172U, "Voltage", LCD_COLOR_LABEL);
    LCD_ShowString(APP_UI_X, 236U, "Status: WAIT", LCD_COLOR_WARN);
}

static void App_SensorTask(void *p_argument)
{
    DHT11_Data_t dht = {0};
    uint16_t raw = 0U;

    (void)p_argument;
    DHT11_Init();

    for (;;)
    {
        SensorData_t sample = {0};
        uint32_t period_ms = APP_SAMPLE_PERIOD_MS;

        if (DHT11_Read(&dht) != 0U)
        {
            /* The S4 lesson uses integer DHT11 readings; keep raw fractions separate. */
            sample.temp_x10 = (int16_t)((int16_t)dht.temp_int * 10);
            sample.humi_x10 = (uint16_t)((uint16_t)dht.humi_int * 10U);
            sample.valid = 1U;
        }
        if (BSP_ADC_TryReadRaw(&raw) == HAL_OK)
        {
            sample.volt_mv = BSP_ADC_ToMillivolt(raw);
            sample.adc_valid = 1U;
        }
        sample.timestamp = xTaskGetTickCount();
        App_PublishSample(&sample);

#if STUDY_STAGE >= 7
        period_ms = Param_GetPeriodMs();
#endif
        /* Delay after every attempt, including a failed sensor read. */
        vTaskDelay(pdMS_TO_TICKS(period_ms));
    }
}

static void App_LcdTask(void *p_argument)
{
    SensorData_t sample;
    char text[16];
    unsigned long ok_count = 0UL;
    unsigned long error_count = 0UL;

    (void)p_argument;
    LCD_Init();
    App_DrawStaticScreen();

    for (;;)
    {
        if (xQueueReceive(g_display_queue, &sample, portMAX_DELAY) != pdPASS)
        {
            continue;
        }
        if (sample.adc_valid != 0U)
        {
            (void)snprintf(text, sizeof(text), "%u.%02u V",
                           (unsigned)(sample.volt_mv / 1000U),
                           (unsigned)((sample.volt_mv % 1000U) / 10U));
            LCD_ShowString(APP_UI_X, 200U, text, LCD_COLOR_TEXT);
        }
        else
        {
            LCD_ShowString(APP_UI_X, 200U, "-.-- V", LCD_COLOR_ERR);
        }

        /* These limits keep both numeric fields at exactly six characters. */
        if ((sample.valid != 0U) && (sample.temp_x10 >= 0) &&
            (sample.temp_x10 <= 999) && (sample.humi_x10 <= 999U))
        {
            (void)snprintf(text, sizeof(text), "%2d.%d C",
                           sample.temp_x10 / 10, sample.temp_x10 % 10);
            LCD_ShowString(APP_UI_X, 72U, text, LCD_COLOR_TEMP);
            (void)snprintf(text, sizeof(text), "%2u.%u %%",
                           (unsigned)(sample.humi_x10 / 10U),
                           (unsigned)(sample.humi_x10 % 10U));
            LCD_ShowString(APP_UI_X, 136U, text, LCD_COLOR_HUMI);
        }
        else
        {
            LCD_ShowString(APP_UI_X, 72U, "--.- C", LCD_COLOR_ERR);
            LCD_ShowString(APP_UI_X, 136U, "--.- %", LCD_COLOR_ERR);
        }
        if ((sample.valid != 0U) && (sample.adc_valid != 0U))
        {
            if (ok_count < 9999UL) { ++ok_count; }
            LCD_ShowString(APP_UI_X, 236U, "Status: OK  ", LCD_COLOR_OK);
        }
        else
        {
            if (error_count < 9999UL) { ++error_count; }
            LCD_ShowString(APP_UI_X, 236U, "Status: ERR ", LCD_COLOR_ERR);
        }
        (void)snprintf(text, sizeof(text), "OK:%-4lu E:%-4lu", ok_count, error_count);
        LCD_ShowString(APP_UI_X, 272U, text, LCD_COLOR_LABEL);
    }
}

void App_Start(void)
{
    BSP_ADC_Init();
#if STUDY_STAGE >= 7
    Param_Load();
#endif
    g_display_queue = xQueueCreate(1U, sizeof(SensorData_t));
    g_uart_queue = xQueueCreate(5U, sizeof(SensorData_t));
    if ((g_display_queue == NULL) || (g_uart_queue == NULL))
    {
        Error_Handler();
    }
#if STUDY_STAGE >= 6
    BSP_UART_Init(APP_UART_BAUD);
#endif
    if (xTaskCreate(App_LcdTask, "lcd", APP_TASK_STACK_WORDS, NULL,
                    APP_LCD_PRIORITY, NULL) != pdPASS)
    {
        Error_Handler();
    }
    if (xTaskCreate(App_SensorTask, "sensor", APP_TASK_STACK_WORDS, NULL,
                    APP_SENSOR_PRIORITY, NULL) != pdPASS)
    {
        Error_Handler();
    }
    if (xTaskCreate(App_UartTask, "uart", APP_TASK_STACK_WORDS, NULL,
                    APP_UART_PRIORITY, &g_uart_task_handle) != pdPASS)
    {
        Error_Handler();
    }
    vTaskStartScheduler();
    Error_Handler();
}

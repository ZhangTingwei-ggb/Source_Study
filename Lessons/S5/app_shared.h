#ifndef SOURCE_STUDY_APP_SHARED_H
#define SOURCE_STUDY_APP_SHARED_H

#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

#ifndef STUDY_STAGE
#define STUDY_STAGE 5
#endif

/** @brief One complete sample; validity flags describe this attempt. */
typedef struct
{
    int16_t temp_x10;
    uint16_t humi_x10;
    uint16_t volt_mv;
    uint8_t valid;
    uint8_t adc_valid;
    TickType_t timestamp;
} SensorData_t;

extern QueueHandle_t g_display_queue;
extern QueueHandle_t g_uart_queue;
extern TaskHandle_t g_uart_task_handle;

/** @brief Initialize the application after GPIO/FSMC, then start scheduling. */
void App_Start(void);
/** @brief Copy a complete snapshot from task context, using the writer's lock. */
void App_GetLatestSample(SensorData_t *p_sample);
/** @brief UART task implementation selected for the current lesson. */
void App_UartTask(void *p_argument);

#endif /* SOURCE_STUDY_APP_SHARED_H */

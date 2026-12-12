/** @file dht11.c
 *  @brief Single-task DHT11 driver using the Cortex-M3 DWT cycle counter.
 */
#include "dht11.h"

#include "main.h"
#include "FreeRTOS.h"
#include "task.h"

#define DHT11_STARTUP_MS           1000U
#define DHT11_START_LOW_MS         20U
#define DHT11_RELEASE_US           20U
#define DHT11_RESPONSE_TIMEOUT_US  120U
#define DHT11_BIT_TIMEOUT_US       100U
#define DHT11_BIT_ONE_MIN_US       40U
#define DHT11_FRAME_SIZE           5U
#define DHT11_BITS_PER_BYTE        8U

static uint32_t s_cycles_per_us = 0U;
static uint8_t s_dht11_initialized = 0U;

/** @brief Enable the 32-bit cycle counter without resetting an active counter. */
static void DHT11_EnableCycleCounter(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;

    if ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0U)
    {
        DWT->CYCCNT = 0U;
        DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    }
}

/** @brief Busy-wait for a short interval; unsigned subtraction handles wrap. */
static void DHT11_DelayUs(uint32_t delay_us)
{
    uint32_t start_cycles = DWT->CYCCNT;
    uint32_t delay_cycles = delay_us * s_cycles_per_us;

    while ((uint32_t)(DWT->CYCCNT - start_cycles) < delay_cycles)
    {
        /* Only short protocol intervals belong in this busy loop. */
    }
}

/** @brief Configure open-drain output so a released bus is never driven high. */
static void DHT11_ConfigureOutput(void)
{
    GPIO_InitTypeDef gpio = {0};

    gpio.Pin = DHT11_DATA_Pin;
    gpio.Mode = GPIO_MODE_OUTPUT_OD;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(DHT11_DATA_GPIO_Port, &gpio);
}

/** @brief Release PG9 as an input; an external pull-up supplies the idle level. */
static void DHT11_ReleaseBus(void)
{
    GPIO_InitTypeDef gpio = {0};

    HAL_GPIO_WritePin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin, GPIO_PIN_SET);
    gpio.Pin = DHT11_DATA_Pin;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(DHT11_DATA_GPIO_Port, &gpio);
}

/** @return One if the requested level is reached; zero if the wait times out. */
static uint8_t DHT11_WaitForLevel(GPIO_PinState level, uint32_t timeout_us)
{
    uint32_t start_cycles = DWT->CYCCNT;
    uint32_t timeout_cycles = timeout_us * s_cycles_per_us;

    while (HAL_GPIO_ReadPin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin) != level)
    {
        if ((uint32_t)(DWT->CYCCNT - start_cycles) >= timeout_cycles)
        {
            return 0U;
        }
    }

    return 1U;
}

/**
 * @brief Read eight MSB-first bits, starting in the first bit's low phase.
 * @param[out] p_byte Written only after all eight bits arrive.
 * @return One on success; zero on a missing rising or falling edge.
 */
static uint8_t DHT11_ReadByte(uint8_t *p_byte)
{
    uint8_t value = 0U;

    for (uint8_t bit_index = 0U; bit_index < DHT11_BITS_PER_BYTE; ++bit_index)
    {
        uint32_t high_start_cycles;
        uint32_t high_cycles;

        if (DHT11_WaitForLevel(GPIO_PIN_SET, DHT11_BIT_TIMEOUT_US) == 0U)
        {
            return 0U;
        }
        high_start_cycles = DWT->CYCCNT;

        if (DHT11_WaitForLevel(GPIO_PIN_RESET, DHT11_BIT_TIMEOUT_US) == 0U)
        {
            return 0U;
        }
        high_cycles = (uint32_t)(DWT->CYCCNT - high_start_cycles);

        value = (uint8_t)(value << 1U);
        if (high_cycles > (DHT11_BIT_ONE_MIN_US * s_cycles_per_us))
        {
            value |= 0x01U;
        }
    }

    *p_byte = value;
    return 1U;
}

/** @brief Receive the response, five bytes, and the final bus release. */
static uint8_t DHT11_ReadFrame(uint8_t *p_frame)
{
    /* Response: approximately 80 us low, then 80 us high, then data starts low. */
    if ((DHT11_WaitForLevel(GPIO_PIN_RESET, DHT11_RESPONSE_TIMEOUT_US) == 0U) ||
        (DHT11_WaitForLevel(GPIO_PIN_SET, DHT11_RESPONSE_TIMEOUT_US) == 0U) ||
        (DHT11_WaitForLevel(GPIO_PIN_RESET, DHT11_RESPONSE_TIMEOUT_US) == 0U))
    {
        return 0U;
    }

    for (uint8_t byte_index = 0U; byte_index < DHT11_FRAME_SIZE; ++byte_index)
    {
        if (DHT11_ReadByte(&p_frame[byte_index]) == 0U)
        {
            return 0U;
        }
    }

    /* The sensor ends its last bit with a low pulse before releasing DATA. */
    return DHT11_WaitForLevel(GPIO_PIN_SET, DHT11_BIT_TIMEOUT_US);
}

void DHT11_Init(void)
{
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
    {
        Error_Handler();
        return;
    }

    if (s_dht11_initialized != 0U)
    {
        return;
    }

    __HAL_RCC_GPIOG_CLK_ENABLE();
    s_cycles_per_us = SystemCoreClock / 1000000U;
    if (s_cycles_per_us == 0U)
    {
        Error_Handler();
        return;
    }

    DHT11_EnableCycleCounter();
    DHT11_ReleaseBus();

    /* One extra tick prevents a phase-dependent delay shorter than one second. */
    vTaskDelay(pdMS_TO_TICKS(DHT11_STARTUP_MS) + 1U);
    s_dht11_initialized = 1U;
}

uint8_t DHT11_Read(DHT11_Data_t *p_data)
{
    uint8_t frame[DHT11_FRAME_SIZE] = {0};
    uint8_t frame_received;
    uint8_t checksum;

    if ((p_data == NULL) || (s_dht11_initialized == 0U) ||
        (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING))
    {
        return 0U;
    }

    DHT11_ConfigureOutput();
    HAL_GPIO_WritePin(DHT11_DATA_GPIO_Port, DHT11_DATA_Pin, GPIO_PIN_RESET);
    vTaskDelay(pdMS_TO_TICKS(DHT11_START_LOW_MS) + 1U);

    /* Protect the release edge as well as reception. Higher-urgency IRQs remain enabled. */
    taskENTER_CRITICAL();
    DHT11_ReleaseBus();
    DHT11_DelayUs(DHT11_RELEASE_US);
    frame_received = DHT11_ReadFrame(frame);
    DHT11_ReleaseBus();
    taskEXIT_CRITICAL();

    /* Every receive path above shares the same bus and critical-section cleanup. */
    if (frame_received == 0U)
    {
        return 0U;
    }

    checksum = (uint8_t)(frame[0] + frame[1] + frame[2] + frame[3]);
    if (checksum != frame[4])
    {
        return 0U;
    }

    p_data->humi_int = frame[0];
    p_data->humi_dec = frame[1];
    p_data->temp_int = frame[2];
    p_data->temp_dec = frame[3];
    p_data->valid = 1U;
    return 1U;
}

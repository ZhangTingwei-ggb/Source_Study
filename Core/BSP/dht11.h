#ifndef SOURCE_STUDY_DHT11_H
#define SOURCE_STUDY_DHT11_H

#include <stdint.h>

/** @brief Raw humidity and temperature bytes from a verified DHT11 frame. */
typedef struct
{
    uint8_t humi_int;  /**< Relative humidity, integer part in percent. */
    uint8_t humi_dec;  /**< Raw humidity fractional byte. */
    uint8_t temp_int;  /**< Temperature integer byte. */
    uint8_t temp_dec;  /**< Raw temperature fractional byte. */
    uint8_t valid;     /**< One after a successful read; unchanged on failure. */
} DHT11_Data_t;

/**
 * @brief Enable GPIOG and DWT, release PG9, and wait for sensor startup.
 * @note Call once from a running task after SystemClock_Config().
 *       This function uses vTaskDelay() and must not run before the scheduler.
 */
void DHT11_Init(void);

/**
 * @brief Receive and verify one complete DHT11 frame.
 * @param[out] p_data Updated only after all edges and the checksum are valid.
 * @return One on success; zero on invalid arguments, missing init, or bad data.
 * @note Use one task only, with at least one second between requests.
 *       This application waits two seconds after each attempt.
 *       Reception masks interrupts allowed to call FreeRTOS for a few ms.
 */
uint8_t DHT11_Read(DHT11_Data_t *p_data);

#endif /* SOURCE_STUDY_DHT11_H */

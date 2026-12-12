#ifndef SOURCE_STUDY_RING_BUFFER_H
#define SOURCE_STUDY_RING_BUFFER_H

#include <stdint.h>

/** @brief Cortex-M3 single-producer/single-consumer byte ring. */
typedef struct
{
    uint8_t *p_storage;
    uint16_t size;
    volatile uint16_t head;
    volatile uint16_t tail;
} RingBuffer_t;

void RingBuffer_Init(RingBuffer_t *p_ring, uint8_t *p_storage, uint16_t size);
/** @return One on success, zero on full/invalid input. One slot stays empty. */
uint8_t RingBuffer_Write(RingBuffer_t *p_ring, uint8_t value);
/** @return One on success, zero on empty/invalid input. */
uint8_t RingBuffer_Read(RingBuffer_t *p_ring, uint8_t *p_value);

#endif /* SOURCE_STUDY_RING_BUFFER_H */

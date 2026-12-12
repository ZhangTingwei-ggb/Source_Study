#include "ring_buffer.h"
#include "main.h"

void RingBuffer_Init(RingBuffer_t *p_ring, uint8_t *p_storage, uint16_t size)
{
    p_ring->p_storage = p_storage;
    p_ring->size = size;
    p_ring->head = 0U;
    p_ring->tail = 0U;
}

uint8_t RingBuffer_Write(RingBuffer_t *p_ring, uint8_t value)
{
    uint16_t next;

    if ((p_ring == NULL) || (p_ring->p_storage == NULL) || (p_ring->size < 2U))
    {
        return 0U;
    }
    next = (uint16_t)((p_ring->head + 1U) % p_ring->size);
    if (next == p_ring->tail)
    {
        return 0U;
    }
    /* Publish the data before publishing the new producer position. */
    __DMB();
    p_ring->p_storage[p_ring->head] = value;
    __DMB();
    p_ring->head = next;
    return 1U;
}

uint8_t RingBuffer_Read(RingBuffer_t *p_ring, uint8_t *p_value)
{
    if ((p_ring == NULL) || (p_value == NULL) || (p_ring->size < 2U) ||
        (p_ring->head == p_ring->tail))
    {
        return 0U;
    }
    __DMB();
    *p_value = p_ring->p_storage[p_ring->tail];
    __DMB();
    p_ring->tail = (uint16_t)((p_ring->tail + 1U) % p_ring->size);
    return 1U;
}

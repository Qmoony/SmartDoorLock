#ifndef RING_BUFFER_H
#define RING_BUFFER_H

#include <stdint.h>

typedef struct
{
    uint8_t *buffer;	/*指向底层数组*/
    uint16_t size;		/*数组大小*/
    volatile uint16_t head;	/*写指针（下一次写入的位置）*/
    volatile uint16_t tail;	/*读指针（下一次读取的位置）*/
    uint16_t reserved;	/*保留字段*/
} RingBuffer_t;

void RingBuffer_Init(RingBuffer_t *rb, uint8_t *buffer, uint16_t size);
uint8_t RingBuffer_Push(RingBuffer_t *rb, uint8_t value);
uint8_t RingBuffer_Pop(RingBuffer_t *rb, uint8_t *value);
uint16_t RingBuffer_Available(const RingBuffer_t *rb);
void RingBuffer_Flush(RingBuffer_t *rb);

#endif /* RING_BUFFER_H */

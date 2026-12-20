/*环形缓冲区(循环队列)*/
#include "ring_buffer.h"

void RingBuffer_Init(RingBuffer_t *rb, uint8_t *buffer, uint16_t size)
{
    rb->buffer = buffer;
    rb->size = size;
    rb->head = 0;
    rb->tail = 0;
    rb->reserved = 0;
}

uint8_t RingBuffer_Push(RingBuffer_t *rb, uint8_t value)
{
    uint16_t next;

	if ((rb->buffer == 0) || (rb->size == 0))	/*检查buffer非空和size非0*/
    {
        return 0;
    }

    next = rb->head + 1U;
    if (next >= rb->size)	/*下次写入位置到末尾绕回到初始位置0*/
    {
        next = 0;
    }

    if (next == rb->tail)	/*缓冲区已满，返回0失败*/
    {
        return 0;
    }

    rb->buffer[rb->head] = value;	/*把值写入 buffer[head]，head = next，返回 1 成功*/
    rb->head = next;
    return 1;
}

uint8_t RingBuffer_Pop(RingBuffer_t *rb, uint8_t *value)
{
    uint16_t next;

    if ((rb->buffer == 0) || (rb->size == 0) || (rb->head == rb->tail))
    {
        return 0;
    }

    if (value != 0)
    {
        *value = rb->buffer[rb->tail];
    }

    next = rb->tail + 1U;
    if (next >= rb->size)	/*下次读取位置到末尾绕回到初始位置0*/
    {
        next = 0;
    }

    rb->tail = next;
    return 1;
}

uint16_t RingBuffer_Available(const RingBuffer_t *rb)
{
    if ((rb->size == 0) || (rb->head >= rb->size) || (rb->tail >= rb->size))
    {
        return 0;
    }

    if (rb->head >= rb->tail)	/*若 head >= tail：数据量 = head - tail*/
    {
        return (uint16_t)(rb->head - rb->tail);
    }

    return (uint16_t)(rb->size - rb->tail + rb->head);	/*若 head < tail（说明已回绕）：数据量 = size - tail + head*/
}

void RingBuffer_Flush(RingBuffer_t *rb)	/*清空，丢弃所有数据*/
{
    rb->head = 0;
    rb->tail = 0;
}

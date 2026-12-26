/*
 * ring_buffer.h - 单生产者/单消费者字节环形队列
 * head 指向下一次写入位置（由生产者推进），tail 指向下一次读取位置（由消费者推进）。
 * head == tail 表示空，next(head) == tail 表示满，因此可用容量比 size 少 1 字节。
 * 串口接收场景中由 USART 中断调用 Push，主循环调用 Pop/Available。
 */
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

/* 绑定调用方提供的存储区并清空队列；buffer 的生命周期须覆盖队列使用期。 */
void RingBuffer_Init(RingBuffer_t *rb, uint8_t *buffer, uint16_t size);

/* 写入队尾：成功返回 1；缓冲区无效或已满（保留一个空槽）时返回 0。 */
uint8_t RingBuffer_Push(RingBuffer_t *rb, uint8_t value);

/* 从队头读取一个字节并返回 1；队列为空或参数无效时返回 0。
 * value 可为 NULL，此时仅出队丢弃数据，不取回内容。 */
uint8_t RingBuffer_Pop(RingBuffer_t *rb, uint8_t *value);

/* 返回当前已存数据字节数；指针无效、size 为 0 或游标越界时返回 0。 */
uint16_t RingBuffer_Available(const RingBuffer_t *rb);

/* 丢弃全部数据：把 head、tail 同时归零，不修改底层存储区。 */
void RingBuffer_Flush(RingBuffer_t *rb);

#endif /* RING_BUFFER_H */

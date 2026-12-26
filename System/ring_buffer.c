/*环形缓冲区(循环队列)*/
/*
 * ring_buffer.c - 用数组和两个游标实现的字节 FIFO
 * 约定：(1) 生产者只改 head，消费者只改 tail；(2) 始终留一个空槽区分“满”和“空”，
 * 所以 size 个槽最多存 size-1 字节。调用方必须保证 rb 本身不是 NULL。
 * 中断里 Push、主循环里 Pop 的单生产者/单消费者用法下，两个 volatile 游标无需关中断。
 */
#include "ring_buffer.h"

/* 绑定外部存储区并复位游标；此函数不分配内存，也不清零底层数组。 */
void RingBuffer_Init(RingBuffer_t *rb, uint8_t *buffer, uint16_t size)
{
    rb->buffer = buffer;
    rb->size = size;
    rb->head = 0;
    rb->tail = 0;
    rb->reserved = 0;
}

/*
 * 向队尾写入一个字节。先计算“若写入后 head 所在位置”，若追到尾游标说明已满，
 * 本次写入失败且不改变任何状态。
 */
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

    /* 数据留在当前 head 槽，只有移动 head 后才对消费者可见；满/空判断不靠额外计数。 */
    rb->buffer[rb->head] = value;	/*把值写入 buffer[head]，head = next，返回 1 成功*/
    rb->head = next;
    return 1;
}

/*
 * 从队头取出一个字节。head == tail 表示空；读取后只移动 tail，旧槽成为新的空槽。
 * value 为 NULL 时允许只出队，便于丢弃数据。
 */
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

/*
 * 根据相对位置计算有效字节数：回绕时数据分成 [tail, size) 和 [0, head) 两段。
 * 先排除空指针、size 为 0 或游标越界的异常状态，避免返回超过容量的假数据量。
 */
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

/* 逻辑清空只需令两游标相等；不必擦除整块数组，之后 Push 会覆盖旧内容。 */
void RingBuffer_Flush(RingBuffer_t *rb)	/*清空，丢弃所有数据*/
{
    rb->head = 0;
    rb->tail = 0;
}

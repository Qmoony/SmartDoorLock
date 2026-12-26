/*
 * sys_uart.h - 三路 USART 轮询发送 + 中断接收
 * 发送为阻塞式；接收由 IRQ 搬入每路自带的环形缓冲区，主循环读取时不会阻塞。
 * 映射：USART1 调试日志，USART2 AS608 指纹，USART3 BLE 串口模块（驱动名 HC-06）。
 */
#ifndef SYS_UART_H
#define SYS_UART_H

#include "stm32f10x.h"
#include "ring_buffer.h"
#include <stdint.h>

#define SYS_UART_RX_BUFFER_SIZE 128U /* 每路接收队列底层数组大小；保留一个空槽，最多存 127 字节。 */

typedef struct
{
    USART_TypeDef *Instance;                      /* 指向 USART1/2/3 寄存器块，由初始化填写。 */
    RingBuffer_t Rx;                              /* 接收队列描述：head 由中断推进，tail 由主循环推进。 */
    uint8_t RxStorage[SYS_UART_RX_BUFFER_SIZE];   /* 队列实际存储区，Rx.buffer 指向此处。 */
} SysUart_t;

extern SysUart_t SysUart1; /* USART1：115200 8N1，固件事件日志输出。 */
extern SysUart_t SysUart2; /* USART2：57600 8N1，AS608 指纹模块。 */
extern SysUart_t SysUart3; /* USART3：9600 8N1，BLE 串口兼容模块。 */

/* 配置三路 UART 的 GPIO、8N1 帧格式、波特率及接收中断；必须在 SysTick_Init() 之后调用。 */
void SysUart_InitAll(void);

/* 轮询等待发送数据寄存器空，再写入一个字节；字节发送完成前函数可能已返回。 */
void SysUart_SendByte(SysUart_t *uart, uint8_t data);

/* 阻塞发送以 '\0' 结尾的字符串；str 为 NULL 时直接返回。 */
void SysUart_SendString(SysUart_t *uart, const char *str);

/* 阻塞发送 data 指向的 len 个原始字节；data 为 NULL 时直接返回。 */
void SysUart_SendBuffer(SysUart_t *uart, const uint8_t *data, uint16_t len);

/* 返回接收队列中还未被取走的字节数。 */
uint16_t SysUart_Available(SysUart_t *uart);

/* 非阻塞读取一个已接收字节：有数据时写入 *data 并返回 1，否则返回 0。 */
uint8_t SysUart_ReadByte(SysUart_t *uart, uint8_t *data);

/* 丢弃接收队列中的全部未读数据。 */
void SysUart_Flush(SysUart_t *uart);

/* 串口接收中断服务例程：把 RXNE 数据压入队列并清除溢出标志，由具体 USARTx_IRQHandler 调用。 */
void SysUart_IrqHandler(SysUart_t *uart);

#endif /* SYS_UART_H */

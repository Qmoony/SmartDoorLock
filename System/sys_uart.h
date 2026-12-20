#ifndef SYS_UART_H
#define SYS_UART_H

#include "stm32f10x.h"
#include "ring_buffer.h"
#include <stdint.h>

#define SYS_UART_RX_BUFFER_SIZE 128U

typedef struct
{
    USART_TypeDef *Instance;
    RingBuffer_t Rx;
    uint8_t RxStorage[SYS_UART_RX_BUFFER_SIZE];
} SysUart_t;

extern SysUart_t SysUart1;
extern SysUart_t SysUart2;
extern SysUart_t SysUart3;

void SysUart_InitAll(void);
void SysUart_SendByte(SysUart_t *uart, uint8_t data);
void SysUart_SendString(SysUart_t *uart, const char *str);
void SysUart_SendBuffer(SysUart_t *uart, const uint8_t *data, uint16_t len);
uint16_t SysUart_Available(SysUart_t *uart);
uint8_t SysUart_ReadByte(SysUart_t *uart, uint8_t *data);
void SysUart_Flush(SysUart_t *uart);
void SysUart_IrqHandler(SysUart_t *uart);

#endif /* SYS_UART_H */

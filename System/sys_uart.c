#include "sys_uart.h"

SysUart_t SysUart1;
SysUart_t SysUart2;
SysUart_t SysUart3;

static void SysUart_ConfigureGpio(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB |
                           RCC_APB2Periph_USART1 | RCC_APB2Periph_AFIO, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2 | RCC_APB1Periph_USART3, ENABLE);

    /* USART1: PA9 TX, PA10 RX */
    gpio.GPIO_Pin = GPIO_Pin_9;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);

    /* USART2: PA2 TX, PA3 RX */
    gpio.GPIO_Pin = GPIO_Pin_2;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_3;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);

    /* USART3: PB10 TX, PB11 RX */
    gpio.GPIO_Pin = GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOB, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_11;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOB, &gpio);
}

static void SysUart_ConfigureOne(SysUart_t *uart, USART_TypeDef *instance,
                                 uint32_t baud, uint8_t irq_channel)
{
    USART_InitTypeDef usart;
    NVIC_InitTypeDef nvic;

    uart->Instance = instance;
    RingBuffer_Init(&uart->Rx, uart->RxStorage, SYS_UART_RX_BUFFER_SIZE);

    USART_DeInit(instance);

    usart.USART_BaudRate = baud;
    usart.USART_WordLength = USART_WordLength_8b;
    usart.USART_StopBits = USART_StopBits_1;
    usart.USART_Parity = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(instance, &usart);

    USART_ITConfig(instance, USART_IT_RXNE, ENABLE);

    nvic.NVIC_IRQChannel = irq_channel;
    nvic.NVIC_IRQChannelPreemptionPriority = 1;
    nvic.NVIC_IRQChannelSubPriority = 0;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);

    USART_Cmd(instance, ENABLE);
}

void SysUart_InitAll(void)
{
    SysUart_ConfigureGpio();
    SysUart_ConfigureOne(&SysUart1, USART1, 115200U, USART1_IRQn);
    SysUart_ConfigureOne(&SysUart2, USART2, 57600U, USART2_IRQn);
    SysUart_ConfigureOne(&SysUart3, USART3, 9600U, USART3_IRQn);
}

void SysUart_SendByte(SysUart_t *uart, uint8_t data)
{
    while (USART_GetFlagStatus(uart->Instance, USART_FLAG_TXE) == RESET)
    {
    }

    USART_SendData(uart->Instance, data);
}

void SysUart_SendString(SysUart_t *uart, const char *str)
{
    if (str == 0)
    {
        return;
    }

    while (*str != '\0')
    {
        SysUart_SendByte(uart, (uint8_t)*str);
        str++;
    }
}

void SysUart_SendBuffer(SysUart_t *uart, const uint8_t *data, uint16_t len)
{
    uint16_t i;

    if (data == 0)
    {
        return;
    }

    for (i = 0; i < len; i++)
    {
        SysUart_SendByte(uart, data[i]);
    }
}

uint16_t SysUart_Available(SysUart_t *uart)
{
    return RingBuffer_Available(&uart->Rx);
}

uint8_t SysUart_ReadByte(SysUart_t *uart, uint8_t *data)
{
    return RingBuffer_Pop(&uart->Rx, data);
}

void SysUart_Flush(SysUart_t *uart)
{
    RingBuffer_Flush(&uart->Rx);
}

void SysUart_IrqHandler(SysUart_t *uart)
{
    uint8_t data;

    if (USART_GetITStatus(uart->Instance, USART_IT_RXNE) != RESET)
    {
        data = (uint8_t)USART_ReceiveData(uart->Instance);
        (void)RingBuffer_Push(&uart->Rx, data);
    }

    if (USART_GetFlagStatus(uart->Instance, USART_FLAG_ORE) != RESET)
    {
        (void)USART_ReceiveData(uart->Instance);
    }
}

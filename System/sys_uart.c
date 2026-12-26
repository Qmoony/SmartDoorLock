/*
 * sys_uart.c - 三路 USART 的 GPIO/参数初始化、阻塞发送与中断接收
 * 本工程三路串口分工（均由 SysUart_InitAll 配置）：
 *   USART1：PA9=TX、PA10=RX，115200 bps，输出解锁/启动日志，主循环直接阻塞发送；
 *   USART2：PA2=TX、PA3=RX， 57600 bps，连接 AS608 指纹模块，收发为其命令协议服务；
 *   USART3：PB10=TX、PB11=RX，9600 bps，连接广播名 HC-06 的 BLE 串口模块，收发 ASCII 行。
 * 三路均为 8 数据位、1 停止位、无校验、无硬件流控。RXNE 中断只入队，协议在主循环解析。
 * 接收队列底层数组为 128 字节，因环形队列保留一个空槽，最多缓存 127 个未读字节，满后新字节丢弃。
 */
#include "sys_uart.h"

/* 三路串口运行状态；Instance、Rx 和 RxStorage 的绑定在 SysUart_ConfigureOne 中完成。 */
SysUart_t SysUart1;
SysUart_t SysUart2;
SysUart_t SysUart3;

/* 使能 GPIO/USART/AFIO 时钟，并设置各路 TX 为复用推挽、RX 为浮空输入。 */
static void SysUart_ConfigureGpio(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB |
                           RCC_APB2Periph_USART1 | RCC_APB2Periph_AFIO, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2 | RCC_APB1Periph_USART3, ENABLE);

    /* USART1 在 APB2：PA9 输出复用推挽，PA10 输入浮空。 */
    /* USART1: PA9 TX, PA10 RX */
    gpio.GPIO_Pin = GPIO_Pin_9;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);

    /* USART2 在 APB1，复用 PA2（TX）/PA3（RX）；GPIO 速度沿用上面的 50 MHz。 */
    /* USART2: PA2 TX, PA3 RX */
    gpio.GPIO_Pin = GPIO_Pin_2;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_3;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);

    /* USART3 在 APB1，复用 PB10（TX）/PB11（RX）。 */
    /* USART3: PB10 TX, PB11 RX */
    gpio.GPIO_Pin = GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOB, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_11;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOB, &gpio);
}

/*
 * 初始化单路串口：绑定外设与私有存储区、清空接收队列、复位并重配外设，
 * 只开启 RXNE（接收数据寄存器非空）中断，最后使能 USART。
 * NVIC 抢占优先级均为 1、子优先级 0；与 Flash 写临界区配合，避免中断访问暂停的 Flash。
 */
static void SysUart_ConfigureOne(SysUart_t *uart, USART_TypeDef *instance,
                                 uint32_t baud, uint8_t irq_channel)
{
    USART_InitTypeDef usart;
    NVIC_InitTypeDef nvic;

    uart->Instance = instance;
    RingBuffer_Init(&uart->Rx, uart->RxStorage, SYS_UART_RX_BUFFER_SIZE);

    USART_DeInit(instance); /* 恢复外设默认值，避免复位后残留上一轮配置。 */

    /* 典型 8N1 全双工帧：8 位数据、1 位停止、无奇偶校验、无 RTS/CTS 流控。 */
    usart.USART_BaudRate = baud;
    usart.USART_WordLength = USART_WordLength_8b;
    usart.USART_StopBits = USART_StopBits_1;
    usart.USART_Parity = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(instance, &usart);

    USART_ITConfig(instance, USART_IT_RXNE, ENABLE); /* 仅在收到一个字节后申请中断。 */

    /* 使能该 USART 对应的 NVIC 通道，抢占优先级 1、子优先级 0。 */
    nvic.NVIC_IRQChannel = irq_channel;
    nvic.NVIC_IRQChannelPreemptionPriority = 1;
    nvic.NVIC_IRQChannelSubPriority = 0;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);

    USART_Cmd(instance, ENABLE);
}

/* 上电统一初始化：先配时钟和引脚，再按各外设连接的模块设置波特率。 */
void SysUart_InitAll(void)
{
    SysUart_ConfigureGpio();
    SysUart_ConfigureOne(&SysUart1, USART1, 115200U, USART1_IRQn); /* 调试日志。 */
    SysUart_ConfigureOne(&SysUart2, USART2, 57600U, USART2_IRQn);  /* AS608 指纹。 */
    SysUart_ConfigureOne(&SysUart3, USART3, 9600U, USART3_IRQn);    /* 蓝牙串口模块。 */
}

void SysUart_SendByte(SysUart_t *uart, uint8_t data)
{
    /* TXE=1 表示发送数据寄存器已空，可写入下一字节；此轮询期间若 UART 未使能不会自行超时。 */
    while (USART_GetFlagStatus(uart->Instance, USART_FLAG_TXE) == RESET)
    {
    }

    USART_SendData(uart->Instance, data);
}

/* 逐字节阻塞发送普通 C 字符串，遇到结尾空字符停止；不发送结尾的 '\0'。 */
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

/* 二进制安全：按 len 发送，不扫描结尾符，因此可承载 AS608 帧中的 0x00 等任意字节。 */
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

/* 主循环查询队列中尚未读走的字节数；只是瞬时快照，期间中断仍可能继续入队。 */
uint16_t SysUart_Available(SysUart_t *uart)
{
    return RingBuffer_Available(&uart->Rx);
}

/* 主循环侧非阻塞出队；返回 RingBuffer_Pop 的结果（1 取到，0 队列空/无效）。 */
uint8_t SysUart_ReadByte(SysUart_t *uart, uint8_t *data)
{
    return RingBuffer_Pop(&uart->Rx, data);
}

/* 清空接收队列，常用于开始一次新的请求/应答会话前丢弃陈旧字节。 */
void SysUart_Flush(SysUart_t *uart)
{
    RingBuffer_Flush(&uart->Rx);
}

/*
 * 公共 USART 中断处理，由 USART1/2/3_IRQHandler 传入对应实例。
 * RXNE 置位时读取接收数据寄存器（读操作同时清标志），压入队列；队列满只丢失新字节。
 * ORE 为接收溢出：CPU 未来得及读走上一个字节又收到下一个，读 DR 清标志后继续接收。
 */
void SysUart_IrqHandler(SysUart_t *uart)
{
    uint8_t data;

    if (USART_GetITStatus(uart->Instance, USART_IT_RXNE) != RESET)
    {
        data = (uint8_t)USART_ReceiveData(uart->Instance);
        (void)RingBuffer_Push(&uart->Rx, data); /* 满时主动丢弃最新的字节，不回压硬件流控。 */
    }

    if (USART_GetFlagStatus(uart->Instance, USART_FLAG_ORE) != RESET)
    {
        (void)USART_ReceiveData(uart->Instance);
    }
}

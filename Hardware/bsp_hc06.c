/*
 * bsp_hc06.c - BLE 串口模块的薄封装
 * SysUart_InitAll() 已把 USART3 配为 9600 8N1；这里只把收发请求转交给 USART3。
 * 模块侧蓝牙连接/断线不由固件管理，收到的数据由 App 按行拼接和解析。
 */
#include "bsp_hc06.h"
#include "sys_uart.h"

/* 丢弃接收队列旧数据，防止上电噪声被当成一条命令。 */
void BspHc06_Init(void)
{
    SysUart_Flush(&SysUart3);
}

/* 应答文本通过 USART3 阻塞发完；返回时字节已写入硬件发送流程，调用方可继续解析。 */
void BspHc06_SendString(const char *str)
{
    SysUart_SendString(&SysUart3, str);
}

/* 非阻塞取一个接收字节：由 USART3 RXNE 中断预先放入环形缓冲，返回 1 表示取到。 */
uint8_t BspHc06_ReadByte(uint8_t *data)
{
    return SysUart_ReadByte(&SysUart3, data);
}

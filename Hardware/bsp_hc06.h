/*
 * bsp_hc06.h - BLE 蓝牙串口模块适配层
 * 实物是广播名仍为 HC-06 的 BLE 串口兼容模块，并非经典蓝牙 SPP；驱动名沿用历史命名。
 * 模块经 USART3（PB10 TX/PB11 RX，9600 8N1）透传 ASCII；SysUart_InitAll() 已配置串口，
 * 本层不发送 AT 指令，只负责清空、发送和接收字节，命令解析在 App 层完成。
 */
#ifndef BSP_HC06_H
#define BSP_HC06_H

#include <stdint.h>

/* 清空 USART3 的接收队列，丢弃初始化前残留的字节；不重新配置模块。 */
void BspHc06_Init(void);

/* 通过 USART3 阻塞发送以空字符结尾的文本；str 为 NULL 时无动作。 */
void BspHc06_SendString(const char *str);

/* 从 USART3 接收队列非阻塞取一个字节：取到写入 *data 并返回 1，无数据返回 0。 */
uint8_t BspHc06_ReadByte(uint8_t *data);

#endif /* BSP_HC06_H */

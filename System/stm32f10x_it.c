/*
 * stm32f10x_it.c - 异常与 USART 中断入口
 * 保持中断简短：节拍中断只加计数；串口中断只取走硬件数据并交给对应环形缓冲，
 * 命令/协议解析均留在主循环，避免在中断里做 Flash 操作或长时间处理。
 */
#include "stm32f10x.h"
#include "stm32f10x_it.h"
#include "sys_tick.h"
#include "sys_uart.h"

/* SysTick 每 1 ms 触发：推进全局毫秒时基。 */
void SysTick_Handler(void)
{
    SysTick_IncTick();
}

/* USART1：固件日志发送通道，接收中断入口仍保留统一处理。 */
void USART1_IRQHandler(void)
{
    SysUart_IrqHandler(&SysUart1);
}

/* USART2：把 AS608 指纹模块返回的字节放入 SysUart2 接收队列。 */
void USART2_IRQHandler(void)
{
    SysUart_IrqHandler(&SysUart2);
}

/* USART3：把蓝牙串口模块收到的命令字节放入 SysUart3 接收队列。 */
void USART3_IRQHandler(void)
{
    SysUart_IrqHandler(&SysUart3);
}

/* 硬件错误（非法访问、未对齐、总线/用法错误等）的最终停靠点。
 * 不返回、不重新初始化外设，便于调试器停在此处定位；继电器保持故障前状态。 */
__attribute__((noreturn)) void HardFault_Handler(void)
{
    while(1)
    {
    }
}

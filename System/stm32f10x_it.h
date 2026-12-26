/*
 * stm32f10x_it.h - 中断服务入口声明
 * 所有入口由硬件异常/中断向量调用，普通业务代码只使用 SysTick_GetMs() 等接口。
 */
#ifndef STM32F10X_IT_H
#define STM32F10X_IT_H

void SysTick_Handler(void);     /* 1 ms 节拍更新。 */
void USART1_IRQHandler(void);   /* 将 USART1 接收事件交给公共 UART 中断处理。 */
void USART2_IRQHandler(void);   /* 接收 AS608 应答字节。 */
void USART3_IRQHandler(void);   /* 接收蓝牙模块发来的命令字节。 */
void HardFault_Handler(void) __attribute__((noreturn)); /* 严重故障时停机，不返回。 */

#endif /* STM32F10X_IT_H */

/*
 * tests/host_include/stm32f10x.h - 主机测试专用的极简设备头替身
 * GCC 测试用 -I tests/host_include 优先于固件包含路径，只提供被测源文件编译所需的类型/宏，
 * 不包含任何真实寄存器、外设地址或时钟配置，避免在 PC 上引入 STM32 标准外设库实现。
 * App/app.c 只用 USART_TypeDef 指针类型和 __WFI()；bsp_as608.c 通过 sys_uart.h 间接需要前者。
 */
#ifndef STM32F10X_H
#define STM32F10X_H

#include <stdint.h>

/* 假外设寄存器块：AS608 主机测试把 SysUart2.Instance 指向寄存器，但替身函数并不访问它。 */
typedef struct
{
    int unused;
} USART_TypeDef;

/* 真实 Cortex-M 的“等待中断”指令在 PC 上不可用，也没有低功耗效果，替换为无操作表达式。 */
#define __WFI() ((void)0)

#endif /* STM32F10X_H */

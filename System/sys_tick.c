/*
 * sys_tick.c - 1 ms 系统节拍
 * 唯一会在中断中改写的时间状态是 s_tick_ms；volatile 防止编译器把忙等中的读缓存到寄存器。
 */
#include "stm32f10x.h"
#include "sys_tick.h"

static volatile uint32_t s_tick_ms = 0; /* 自 SysTick_Init() 起累加的毫秒数，由中断推进。 */

void SysTick_Init(void)
{
    /* SystemCoreClock 为 CPU 主频（本工程 72 MHz），除 1000 得到每 1 ms 的计数值。
     * SysTick_Config 同时设置最低优先级并使能中断；重装值超出 24 位等失败情况视为致命错误。 */
    if (SysTick_Config(SystemCoreClock / 1000U) != 0U)	/*将SysTick配置成1ms产生一次中断*/
    {
        while (1)
        {
        }
    }
}

/* 32 位对齐读取在 Cortex-M3 上是单次原子访问，调用方无需额外关中断。 */
uint32_t SysTick_GetMs(void)
{
    return s_tick_ms;	/*返回全局毫秒计数s_tick_ms*/
}

void SysTick_DelayMs(uint32_t ms)
{
    uint32_t start = s_tick_ms;

    /* 用“当前值 - 起点”的无符号差比较，计数器跨 0xFFFFFFFF 回绕时仍正确；
     * ms 为 0 时条件直接不成立。等待期间依赖 SysTick 中断继续运行。 */
    while ((uint32_t)(s_tick_ms - start) < ms)	/*忙等延时*/
    {
    }
}

/* 只由 SysTick_Handler 每个节拍调用一次；溢出回绕正是差值计时所需的模运算。 */
void SysTick_IncTick(void)
{
    s_tick_ms++;	/*毫秒计数加1*/
}

#include "stm32f10x.h"
#include "sys_tick.h"

static volatile uint32_t s_tick_ms = 0;

void SysTick_Init(void)
{
    if (SysTick_Config(SystemCoreClock / 1000U) != 0U)	/*将SysTick配置成1ms产生一次中断*/
    {
        while (1)
        {
        }
    }
}

uint32_t SysTick_GetMs(void)
{
    return s_tick_ms;	/*返回全局毫秒计数s_tick_ms*/
}

void SysTick_DelayMs(uint32_t ms)
{
    uint32_t start = s_tick_ms;

    while ((uint32_t)(s_tick_ms - start) < ms)	/*忙等延时*/
    {
    }
}

void SysTick_IncTick(void)
{
    s_tick_ms++;	/*毫秒计数加1*/
}

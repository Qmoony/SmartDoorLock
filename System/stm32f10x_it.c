#include "stm32f10x.h"
#include "stm32f10x_it.h"
#include "sys_tick.h"
#include "sys_uart.h"

void SysTick_Handler(void)
{
    SysTick_IncTick();
}

void USART1_IRQHandler(void)
{
    SysUart_IrqHandler(&SysUart1);
}

void USART2_IRQHandler(void)
{
    SysUart_IrqHandler(&SysUart2);
}

void USART3_IRQHandler(void)
{
    SysUart_IrqHandler(&SysUart3);
}

__attribute__((noreturn)) void HardFault_Handler(void)
{
    while(1)
    {
    }
}

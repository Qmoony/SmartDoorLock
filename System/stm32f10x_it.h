#ifndef STM32F10X_IT_H
#define STM32F10X_IT_H

void SysTick_Handler(void);
void USART1_IRQHandler(void);
void USART2_IRQHandler(void);
void USART3_IRQHandler(void);
void HardFault_Handler(void) __attribute__((noreturn));

#endif /* STM32F10X_IT_H */

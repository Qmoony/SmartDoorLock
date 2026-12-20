#ifndef SYS_TICK_H
#define SYS_TICK_H

#include <stdint.h>

void SysTick_Init(void);
uint32_t SysTick_GetMs(void);
void SysTick_DelayMs(uint32_t ms);
void SysTick_IncTick(void);

#endif /* SYS_TICK_H */

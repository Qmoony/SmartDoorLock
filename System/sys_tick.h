/*
 * sys_tick.h - 基于 Cortex-M SysTick 的 1 ms 系统节拍
 * 中断只负责递增毫秒计数，业务层通过 SysTick_GetMs() 获取单调计时基准。
 */
#ifndef SYS_TICK_H
#define SYS_TICK_H

#include <stdint.h>

/* 配置 SysTick 每 1 ms 中断一次；配置失败会停留在死循环中。 */
void SysTick_Init(void);

/* 返回启动以来的毫秒节拍数；约 49.7 天回绕，32 位无符号差值可跨越回绕点。 */
uint32_t SysTick_GetMs(void);

/* 忙等 ms 毫秒，依赖 SysTick_IncTick() 被周期调用；不进入低功耗休眠。 */
void SysTick_DelayMs(uint32_t ms);

/* 节拍加一；正常由 SysTick_Handler 中断调用，主机测试可直接推进时钟。 */
void SysTick_IncTick(void);

#endif /* SYS_TICK_H */

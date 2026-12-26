/*
 * bsp_relay.h - 门锁执行继电器控制
 * 3 路继电器模块的 CH1 由 PB13 高电平驱动；吸合时 COM-NO 闭合给电磁锁通电开锁，
 * 释放时触点断开、锁断电复位。本层只控制逻辑引脚，不直接驱动大电流锁回路。
 */
#ifndef BSP_RELAY_H
#define BSP_RELAY_H

#include <stdint.h>

/* 配置 PB13 为推挽输出并先输出低电平，确保上电初始化期间继电器释放。 */
void BspRelay_Init(void);

/* 设置 CH1 输出：on 非 0 吸合（开锁），on 为 0 释放（上锁）。 */
void BspRelay_Set(uint8_t on);

/* 回读 PB13 输出数据位：输出高电平返回 1，低电平返回 0。 */
uint8_t BspRelay_Get(void);

#endif /* BSP_RELAY_H */

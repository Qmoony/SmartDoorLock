/*
 * bsp_keypad.h - 4x4 矩阵键盘扫描
 * 物理键位按“行优先”映射为 1 2 3 A / 4 5 6 B / 7 8 9 C / * 0 # D；
 * 扫描函数带连续两次读数一致的软件消抖，并且按住不放只产生一次按键事件。
 */
#ifndef BSP_KEYPAD_H
#define BSP_KEYPAD_H

#include <stdint.h>

/* 配置四行开漏输出、四列上拉输入，释放全部行线并清除消抖状态。 */
void BspKeypad_Init(void);

/*
 * 执行一次矩阵扫描（内部含短延时）。返回按键字符（'0'~'9'、'A'~'D'、'*'、'#'），
 * 无按键、消抖未通过或按键仍处于按住状态时返回 0。由主循环约每 10 ms 调用一次。
 */
uint8_t BspKeypad_Scan(void);

#endif /* BSP_KEYPAD_H */

/*
 * bsp_oled.h - SSD1306 128x64 OLED（I2C1，地址 0x78/7 位写法 0x3C）
 * 采用“RAM 显存 + 按需刷新”：ShowString/Clear 只修改本地 8 页显存，调用 Refresh 才发到屏幕。
 * 文本仅支持 5x7 ASCII 可打印字符，其他字节显示为 '?'，每个字符占 6 列（5 列字形+1 列间隔）。
 */
#ifndef BSP_OLED_H
#define BSP_OLED_H

#include <stdint.h>

/* 配置 I2C1（PB6=SCL、PB7=SDA），延时等待并下发 SSD1306 初始化序列，清空显存并刷新一次。 */
void BspOled_Init(void);

/* 仅发送“开启显示”命令（0xAF），不改变 RAM 显存或重新初始化面板。 */
void BspOled_DisplayOn(void);

/* 仅发送“关闭显示”命令（0xAE）使面板熄灭，RAM 显存保留；发送命令仍可唤醒面板。 */
void BspOled_DisplayOff(void);

/* 将本地显存全部清零，不立即发送到面板；下一次 Refresh 后屏幕才变空。 */
void BspOled_Clear(void);

/* 把 8 页显存整屏写入面板；每页 128 字节，逐列对应页内 8 个纵向像素。 */
void BspOled_Refresh(void);

/*
 * 在显存中从列 x（0~127）、页 page（0~7，每页高 8 像素）开始写 ASCII 字符串。
 * 仅接受 0x20~0x7E 可打印字符，其他字符以 '?' 代替；每个字符步进 6 列，
 * 超出右边界（列 127）的部分直接裁掉，不换行。str 为 NULL 或 page 越界时不绘制。
 * 修改仅在显存中，需随后调用 BspOled_Refresh() 才会显示。
 */
void BspOled_ShowString(uint8_t x, uint8_t page, const char *str);

#endif /* BSP_OLED_H */

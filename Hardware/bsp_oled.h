#ifndef BSP_OLED_H
#define BSP_OLED_H

#include <stdint.h>

void BspOled_Init(void);
void BspOled_DisplayOn(void);
void BspOled_DisplayOff(void);
void BspOled_Clear(void);
void BspOled_Refresh(void);
void BspOled_ShowString(uint8_t x, uint8_t page, const char *str);

#endif /* BSP_OLED_H */

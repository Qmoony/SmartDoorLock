#ifndef BSP_KEYPAD_H
#define BSP_KEYPAD_H

#include <stdint.h>

void BspKeypad_Init(void);
uint8_t BspKeypad_Scan(void);

#endif /* BSP_KEYPAD_H */

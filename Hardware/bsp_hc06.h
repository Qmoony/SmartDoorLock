#ifndef BSP_HC06_H
#define BSP_HC06_H

#include <stdint.h>

void BspHc06_Init(void);
void BspHc06_SendString(const char *str);
uint8_t BspHc06_ReadByte(uint8_t *data);

#endif /* BSP_HC06_H */

#ifndef BSP_RELAY_H
#define BSP_RELAY_H

#include <stdint.h>

void BspRelay_Init(void);
void BspRelay_Set(uint8_t on);
uint8_t BspRelay_Get(void);

#endif /* BSP_RELAY_H */

#ifndef BSP_RFID_H
#define BSP_RFID_H

#include <stdint.h>

void BspRfid_Init(void);
uint8_t BspRfid_ReadUid(uint8_t uid[4]);

#endif /* BSP_RFID_H */

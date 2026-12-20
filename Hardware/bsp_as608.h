#ifndef BSP_AS608_H
#define BSP_AS608_H

#include <stdint.h>

uint8_t BspAs608_Init(void);
uint8_t BspAs608_IsAvailable(void);
uint8_t BspAs608_GetImage(void);
uint8_t BspAs608_Image2Tz(uint8_t buffer);
uint8_t BspAs608_Search(uint16_t *page, uint16_t *score);
uint8_t BspAs608_RegModel(void);
uint8_t BspAs608_StoreModel(uint16_t page);
uint8_t BspAs608_DeleteModel(uint16_t page, uint16_t count);

#endif /* BSP_AS608_H */

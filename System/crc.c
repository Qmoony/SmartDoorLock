#include "crc.h"

uint16_t Crc16_Calc(const uint8_t *data, uint16_t length)
{
    uint16_t crc = 0xFFFFU;
    uint16_t i;
    uint8_t bit;

    for (i = 0; i < length; i++)
    {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (bit = 0; bit < 8U; bit++)
        {
            if ((crc & 0x8000U) != 0U)
            {
                crc = (uint16_t)((uint32_t)crc << 1);
                crc ^= 0x1021U;
            }
            else
            {
                crc = (uint16_t)((uint32_t)crc << 1);
            }
        }
    }

    return crc;
}

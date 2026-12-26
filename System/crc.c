/*
 * crc.c - 逐位实现的 CRC-16/CCITT-FALSE
 * 参数固定为“初值 0xFFFF、多项式 0x1021、MSB 优先”，与常见查表法结果等价；
 * 这里不建表，节省 MCU 常量空间。该算法只用于发现传输/存储损坏，不能防篡改。
 */
#include "crc.h"

uint16_t Crc16_Calc(const uint8_t *data, uint16_t length)
{
    uint16_t crc = 0xFFFFU; /* CCITT-FALSE 的初始余数，也是空输入的返回值。 */
    uint16_t i;
    uint8_t bit;

    for (i = 0; i < length; i++)
    {
        /* 当前字节先与余数高 8 位异或，再把它逐位从最高位移出。 */
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (bit = 0; bit < 8U; bit++)
        {
            /* 先移出最高位；若移出的是 1，则与生成多项式 0x1021 异或。 */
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

    return crc; /* 不做最终异或；返回 16 位无符号校验值。 */
}

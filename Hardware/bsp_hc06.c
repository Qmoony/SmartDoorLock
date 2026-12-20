#include "bsp_hc06.h"
#include "sys_uart.h"

void BspHc06_Init(void)
{
    SysUart_Flush(&SysUart3);
}

void BspHc06_SendString(const char *str)
{
    SysUart_SendString(&SysUart3, str);
}

uint8_t BspHc06_ReadByte(uint8_t *data)
{
    return SysUart_ReadByte(&SysUart3, data);
}

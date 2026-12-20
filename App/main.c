#include "stm32f10x.h"
#include "sys_tick.h"
#include "sys_uart.h"
#include "bsp_keypad.h"
#include "bsp_relay.h"
#include "bsp_oled.h"
#include "bsp_rfid.h"
#include "bsp_hc06.h"
#include "bsp_as608.h"
#include "storage.h"
#include "app.h"

int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);

    SysTick_Init();
    SysUart_InitAll();
    BspRelay_Init();
    BspOled_Init();
    BspKeypad_Init();
    BspRfid_Init();
    BspHc06_Init();
    (void)BspAs608_Init();
    Storage_Init();

    App_Init();

    while (1)
    {
        App_Loop();
    }
}

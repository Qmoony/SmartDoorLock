/*
 * main.c - SmartDoorLock 固件入口（裸机前后台架构，无 RTOS）
 * 上电后一次性配置中断分组、系统节拍和各硬件模块，再初始化门锁业务；
 * 此后只在 while(1) 中反复调用 App_Loop()，所有交互由该函数内的轮询/状态机完成。
 */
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
    /* 优先级分组 2：高 2 位抢占优先级、低 2 位子优先级；具体通道由各驱动配置。 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);

    /* 先建立 1 ms 时基：UART/OLED/RC522/AS608 驱动中的延时与超时都依赖 SysTick。 */
    SysTick_Init();
    SysUart_InitAll();   /* USART1 日志、USART2 AS608、USART3 BLE，均为中断接收。 */
    BspRelay_Init();     /* 尽早把 PB13 置低，确保门锁默认释放。 */
    BspOled_Init();      /* 初始化 SSD1306 并清除显存。 */
    BspKeypad_Init();
    BspRfid_Init();
    BspHc06_Init();      /* 只清 USART3 接收队列，串口参数已在上面统一配置。 */
    (void)BspAs608_Init(); /* 指纹模块可能未接；握手失败不阻止门锁其余功能启动。 */
    Storage_Init();      /* 从 Flash 载入配置；无效时恢复默认密码/空名单。 */

    App_Init();          /* 在硬件与配置就绪后复位业务状态，显示启动画面。 */

    /* 超级主循环：没有退出条件，复位后重新从 main 开始。 */
    while (1)
    {
        App_Loop();
    }
}

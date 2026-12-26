/*
 * bsp_keypad.c - 4x4 矩阵键盘 GPIO 行扫描
 * 行线开漏输出，列线内部上拉输入。扫描时逐行输出低电平、其余行写 1 释放为高阻，
 * 再读列线：按键导通会把对应列拉低。先把原始位置(row*4+col+1)与上次读数比较，连续两次相同
 * 才确认稳定；按下只上报一次，必须释放回无键后才能再次触发。
 */
#include "stm32f10x.h"
#include "bsp_keypad.h"

/* Row pins: PA0, PA1, PA8, PB0 */
/* Column pins: PB1, PB5, PB8, PB9 */
/* 行索引 0~3 依次对应 PA0、PA1、PA8、PB0；端口与引脚分表存放以便逐行切换。 */
static GPIO_TypeDef * const s_row_port[4] = { GPIOA, GPIOA, GPIOA, GPIOB };
static const uint16_t s_row_pin[4] = { GPIO_Pin_0, GPIO_Pin_1, GPIO_Pin_8, GPIO_Pin_0 };

/* 列索引 0~3 依次对应 PB1、PB5、PB8、PB9，全部在 GPIOB 上；输入上拉，键按下读到低电平。 */
static GPIO_TypeDef * const s_col_port[4] = { GPIOB, GPIOB, GPIOB, GPIOB };
static const uint16_t s_col_pin[4] = { GPIO_Pin_1, GPIO_Pin_5, GPIO_Pin_8, GPIO_Pin_9 };

/* 行优先键值表：s_key_map[row][col]，与物理布局一致，最后一行是 *,0,#,D。 */
static const uint8_t s_key_map[4][4] =
{
    { '1', '2', '3', 'A' },
    { '4', '5', '6', 'B' },
    { '7', '8', '9', 'C' },
    { '*', '0', '#', 'D' }
};

/* 消抖状态：s_last_raw 是上一次读到的原始键位，s_stable 是已确认的稳定键位（0=无键）。 */
static uint8_t s_last_raw = 0;
static uint8_t s_stable = 0;

/* 极短的软件延时，等待行列电平稳定；volatile 循环变量防止空循环被编译器优化掉。 */
static void Keypad_Delay(void)
{
    volatile uint8_t i;

    for (i = 0; i < 50U; i++)
    {
    }
}

/* 初始化四行四列。行线先置高（开漏相当于释放），列线内部上拉；复位消抖状态。 */
void BspKeypad_Init(void)
{
    GPIO_InitTypeDef gpio;
    uint8_t i;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);

    /* 四行：开漏输出。写 1 时管子关断、该行呈高阻；写 0 时拉低选中行，由按下的键导通到列线。 */
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Mode = GPIO_Mode_Out_OD;

    /* PA0/PA1/PA8 对应前三行，PB0 对应第四行。 */
    gpio.GPIO_Pin = GPIO_Pin_0 | GPIO_Pin_1 | GPIO_Pin_8;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_0;
    GPIO_Init(GPIOB, &gpio);

    for (i = 0; i < 4U; i++)
    {
        GPIO_SetBits(s_row_port[i], s_row_pin[i]); /* 所有行先写 1 释放为高阻，等待逐行拉低扫描。 */
    }

    /* 四列 PB1/PB5/PB8/PB9：输入上拉，未按键时为高，键按下时被选中行拉低。 */
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    gpio.GPIO_Pin = GPIO_Pin_1 | GPIO_Pin_5 | GPIO_Pin_8 | GPIO_Pin_9;
    GPIO_Init(GPIOB, &gpio);

    s_last_raw = 0;
    s_stable = 0;
}

/*
 * 单次原始扫描：依次选中每一行，读取四列中第一个低电平并按行优先编号 1~16；
 * 无键返回 0。返回前把当前行恢复高电平，避免结束后仍有行被拉低。
 */
static uint8_t BspKeypad_ReadMatrix(void)
{
    uint8_t row;
    uint8_t col;
    uint8_t i;

    for (row = 0; row < 4U; row++)
    {
        /* 每次只让当前行输出低电平，其余行保持高（释放），避免多行同时导通造成歧义。 */
        for (i = 0; i < 4U; i++)
        {
            GPIO_SetBits(s_row_port[i], s_row_pin[i]);
        }

        GPIO_ResetBits(s_row_port[row], s_row_pin[row]);
        Keypad_Delay(); /* 等电平经列上拉/走线稳定后再读列。 */

        for (col = 0; col < 4U; col++)
        {
            if (GPIO_ReadInputDataBit(s_col_port[col], s_col_pin[col]) == Bit_RESET)
            {
                /* 当前行+列被拉低即该键导通；先恢复行电平再返回 1 起始的原始键位。 */
                GPIO_SetBits(s_row_port[row], s_row_pin[row]);
                return (uint8_t)((row * 4U) + col + 1U);
            }
        }

        GPIO_SetBits(s_row_port[row], s_row_pin[row]);
    }

    return 0;
}

/*
 * 带消抖的按键事件读取，返回 0 表示本次没有新按键。
 * 第一次看到新原始值只记录 s_last_raw；下一次仍读到同一值才视为稳定。稳定后若与上次
 * 已上报键不同且非 0 就换算成字符上报，并把 s_stable 更新为该值，因此长按不会连发。
 * 松手时先观察到 0（与上次按下值不同→只更新 last_raw），再确认稳定为 0，不产生事件。
 */
uint8_t BspKeypad_Scan(void)
{
    uint8_t raw;
    uint8_t index;

    raw = BspKeypad_ReadMatrix();

    /* 读数刚发生变化：仅记录，不立即上报，下一次扫描继续确认。 */
    if (raw != s_last_raw)
    {
        s_last_raw = raw;
        return 0;
    }

    /* 两次读数相同但尚未等于上次已确认状态：若是按下键则上报一次；raw=0 只更新状态。 */
    if (raw != s_stable)
    {
        s_stable = raw;
        if (raw != 0)
        {
            /* 原始编号 1..16 转成从 0 开始的行列下标，再查表得到实际键值。 */
            index = (uint8_t)(raw - 1U);
            return s_key_map[index / 4U][index % 4U];
        }
    }

    /* 按住不放（raw == s_stable 且非 0）或已确认无键：本次无新事件。 */
    return 0;
}

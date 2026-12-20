#include "stm32f10x.h"
#include "bsp_keypad.h"

/* Row pins: PA0, PA1, PA8, PB0 */
/* Column pins: PB1, PB5, PB8, PB9 */
static GPIO_TypeDef * const s_row_port[4] = { GPIOA, GPIOA, GPIOA, GPIOB };
static const uint16_t s_row_pin[4] = { GPIO_Pin_0, GPIO_Pin_1, GPIO_Pin_8, GPIO_Pin_0 };

static GPIO_TypeDef * const s_col_port[4] = { GPIOB, GPIOB, GPIOB, GPIOB };
static const uint16_t s_col_pin[4] = { GPIO_Pin_1, GPIO_Pin_5, GPIO_Pin_8, GPIO_Pin_9 };

static const uint8_t s_key_map[4][4] =
{
    { '1', '2', '3', 'A' },
    { '4', '5', '6', 'B' },
    { '7', '8', '9', 'C' },
    { '*', '0', '#', 'D' }
};

static uint8_t s_last_raw = 0;
static uint8_t s_stable = 0;

static void Keypad_Delay(void)
{
    volatile uint8_t i;

    for (i = 0; i < 50U; i++)
    {
    }
}

void BspKeypad_Init(void)
{
    GPIO_InitTypeDef gpio;
    uint8_t i;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);

    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Mode = GPIO_Mode_Out_OD;

    gpio.GPIO_Pin = GPIO_Pin_0 | GPIO_Pin_1 | GPIO_Pin_8;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_0;
    GPIO_Init(GPIOB, &gpio);

    for (i = 0; i < 4U; i++)
    {
        GPIO_SetBits(s_row_port[i], s_row_pin[i]);
    }

    gpio.GPIO_Mode = GPIO_Mode_IPU;
    gpio.GPIO_Pin = GPIO_Pin_1 | GPIO_Pin_5 | GPIO_Pin_8 | GPIO_Pin_9;
    GPIO_Init(GPIOB, &gpio);

    s_last_raw = 0;
    s_stable = 0;
}

static uint8_t BspKeypad_ReadMatrix(void)
{
    uint8_t row;
    uint8_t col;
    uint8_t i;

    for (row = 0; row < 4U; row++)
    {
        for (i = 0; i < 4U; i++)
        {
            GPIO_SetBits(s_row_port[i], s_row_pin[i]);
        }

        GPIO_ResetBits(s_row_port[row], s_row_pin[row]);
        Keypad_Delay();

        for (col = 0; col < 4U; col++)
        {
            if (GPIO_ReadInputDataBit(s_col_port[col], s_col_pin[col]) == Bit_RESET)
            {
                GPIO_SetBits(s_row_port[row], s_row_pin[row]);
                return (uint8_t)((row * 4U) + col + 1U);
            }
        }

        GPIO_SetBits(s_row_port[row], s_row_pin[row]);
    }

    return 0;
}

uint8_t BspKeypad_Scan(void)
{
    uint8_t raw;
    uint8_t index;

    raw = BspKeypad_ReadMatrix();

    if (raw != s_last_raw)
    {
        s_last_raw = raw;
        return 0;
    }

    if (raw != s_stable)
    {
        s_stable = raw;
        if (raw != 0)
        {
            index = (uint8_t)(raw - 1U);
            return s_key_map[index / 4U][index % 4U];
        }
    }

    return 0;
}

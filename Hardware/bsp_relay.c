#include "stm32f10x.h"
#include "bsp_relay.h"

/* Relay channel CH1: PB13, active high, IN1 high means unlock. */
void BspRelay_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    GPIO_ResetBits(GPIOB, GPIO_Pin_13);

    gpio.GPIO_Pin = GPIO_Pin_13;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(GPIOB, &gpio);

    GPIO_ResetBits(GPIOB, GPIO_Pin_13);
}

void BspRelay_Set(uint8_t on)
{
    if (on != 0U)
    {
        GPIO_SetBits(GPIOB, GPIO_Pin_13);
    }
    else
    {
        GPIO_ResetBits(GPIOB, GPIO_Pin_13);
    }
}

uint8_t BspRelay_Get(void)
{
    return (GPIO_ReadOutputDataBit(GPIOB, GPIO_Pin_13) == Bit_SET) ? 1U : 0U;
}

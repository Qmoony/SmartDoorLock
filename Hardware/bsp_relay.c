/*
 * bsp_relay.c - 继电器 CH1 的 GPIO 输出控制
 * 高电平有效：PB13=1 时 IN1 被拉高，模块线圈吸合、COM-NO 闭合，门锁得电缩回；
 * PB13=0 时线圈释放，锁断电弹出。上电应尽快进入释放状态，避免误开锁。
 */
#include "stm32f10x.h"
#include "bsp_relay.h"

/* Relay channel CH1: PB13, active high, IN1 high means unlock. */
void BspRelay_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    /* 先把输出锁存器清 0，再切换成推挽输出，避免配置成输出的瞬间出现高电平毛刺。 */
    GPIO_ResetBits(GPIOB, GPIO_Pin_13);

    gpio.GPIO_Pin = GPIO_Pin_13;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP; /* 推挽输出可主动给出高/低电平驱动模块 IN1。 */
    GPIO_Init(GPIOB, &gpio);

    GPIO_ResetBits(GPIOB, GPIO_Pin_13); /* 配置完成后再释放一次，保证初始为上锁状态。 */
}

/* 开锁/上锁动作集中在此：任何非 0 值统一映射为高电平，0 为低电平。 */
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

/* 读取输出数据寄存器（最近写入的目标电平），不是引脚上的实际回读电平。 */
uint8_t BspRelay_Get(void)
{
    return (GPIO_ReadOutputDataBit(GPIOB, GPIO_Pin_13) == Bit_SET) ? 1U : 0U;
}

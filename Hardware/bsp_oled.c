/*
 * bsp_oled.c - SSD1306 128x64 OLED 的 I2C 驱动（软件显存缓冲）
 * 硬件：I2C1 复用 PB6=SCL、PB7=SDA，开漏交替功能；从机地址 0x78 是 7 位地址 0x3C 左移一位。
 * 显存 s_framebuffer[8][128]：8 个 page，每 page 纵向 8 像素，每字节从低位到高位对应页内从上到下的 8 行。
 * 绘图函数只改 RAM 显存；BspOled_Refresh() 才通过 I2C 把整屏送到面板。发送全为阻塞轮询，带计数超时。
 * 字体为 5 列 x 7 行点阵（实际字模 5 字节/字符，列内低位在上），第 8 行留空，字符间隔另加 1 个空列。
 */
#include "stm32f10x.h"
#include "bsp_oled.h"
#include "sys_tick.h"
#include <string.h>

/* OLED_ADDRESS：I2C 从机写地址字节；OLED_I2C_TIMEOUT：等待事件的最大轮询次数，不是毫秒数。 */
#define OLED_I2C I2C1
#define OLED_ADDRESS 0x78U
#define OLED_I2C_CLOCK 100000U
#define OLED_I2C_TIMEOUT 5000U

/* 本地显存：[页][列]，共 8*128 字节，对应 128x64 单色像素；1 为点亮。 */
static uint8_t s_framebuffer[8][128];

/* Standard 5x7 ASCII font, one page per character.
 * 95 个可打印 ASCII 字符（0x20 空格 ~ 0x7E '~'）按码值顺序排列；
 * s_font[c-0x20][0..4] 是一个字符从左到右 5 列的字模字节，每字节 bit0 在上、bit6 在下。 */
static const uint8_t s_font[95][5] =
{
    { 0x00, 0x00, 0x00, 0x00, 0x00 }, /* space */
    { 0x00, 0x00, 0x5F, 0x00, 0x00 }, /* ! */
    { 0x00, 0x07, 0x00, 0x07, 0x00 }, /* " */
    { 0x14, 0x7F, 0x14, 0x7F, 0x14 }, /* # */
    { 0x24, 0x2A, 0x7F, 0x2A, 0x12 }, /* $ */
    { 0x23, 0x13, 0x08, 0x64, 0x62 }, /* % */
    { 0x36, 0x49, 0x55, 0x22, 0x50 }, /* & */
    { 0x00, 0x05, 0x03, 0x00, 0x00 }, /* ' */
    { 0x00, 0x1C, 0x22, 0x41, 0x00 }, /* ( */
    { 0x00, 0x41, 0x22, 0x1C, 0x00 }, /* ) */
    { 0x14, 0x08, 0x3E, 0x08, 0x14 }, /* * */
    { 0x08, 0x08, 0x3E, 0x08, 0x08 }, /* + */
    { 0x00, 0x50, 0x30, 0x00, 0x00 }, /* , */
    { 0x08, 0x08, 0x08, 0x08, 0x08 }, /* - */
    { 0x00, 0x60, 0x60, 0x00, 0x00 }, /* . */
    { 0x20, 0x10, 0x08, 0x04, 0x02 }, /* / */
    { 0x3E, 0x51, 0x49, 0x45, 0x3E }, /* 0 */
    { 0x00, 0x42, 0x7F, 0x40, 0x00 }, /* 1 */
    { 0x42, 0x61, 0x51, 0x49, 0x46 }, /* 2 */
    { 0x21, 0x41, 0x45, 0x4B, 0x31 }, /* 3 */
    { 0x18, 0x14, 0x12, 0x7F, 0x10 }, /* 4 */
    { 0x27, 0x45, 0x45, 0x45, 0x39 }, /* 5 */
    { 0x3C, 0x4A, 0x49, 0x49, 0x30 }, /* 6 */
    { 0x01, 0x71, 0x09, 0x05, 0x03 }, /* 7 */
    { 0x36, 0x49, 0x49, 0x49, 0x36 }, /* 8 */
    { 0x06, 0x49, 0x49, 0x29, 0x1E }, /* 9 */
    { 0x00, 0x36, 0x36, 0x00, 0x00 }, /* : */
    { 0x00, 0x56, 0x36, 0x00, 0x00 }, /* ; */
    { 0x08, 0x14, 0x22, 0x41, 0x00 }, /* < */
    { 0x14, 0x14, 0x14, 0x14, 0x14 }, /* = */
    { 0x00, 0x41, 0x22, 0x14, 0x08 }, /* > */
    { 0x02, 0x01, 0x51, 0x09, 0x06 }, /* ? */
    { 0x32, 0x49, 0x79, 0x41, 0x3E }, /* @ */
    { 0x7E, 0x11, 0x11, 0x11, 0x7E }, /* A */
    { 0x7F, 0x49, 0x49, 0x49, 0x36 }, /* B */
    { 0x3E, 0x41, 0x41, 0x41, 0x22 }, /* C */
    { 0x7F, 0x41, 0x41, 0x22, 0x1C }, /* D */
    { 0x7F, 0x49, 0x49, 0x49, 0x41 }, /* E */
    { 0x7F, 0x09, 0x09, 0x09, 0x01 }, /* F */
    { 0x3E, 0x41, 0x49, 0x49, 0x7A }, /* G */
    { 0x7F, 0x08, 0x08, 0x08, 0x7F }, /* H */
    { 0x00, 0x41, 0x7F, 0x41, 0x00 }, /* I */
    { 0x20, 0x40, 0x41, 0x3F, 0x01 }, /* J */
    { 0x7F, 0x08, 0x14, 0x22, 0x41 }, /* K */
    { 0x7F, 0x40, 0x40, 0x40, 0x40 }, /* L */
    { 0x7F, 0x02, 0x0C, 0x02, 0x7F }, /* M */
    { 0x7F, 0x04, 0x08, 0x10, 0x7F }, /* N */
    { 0x3E, 0x41, 0x41, 0x41, 0x3E }, /* O */
    { 0x7F, 0x09, 0x09, 0x09, 0x06 }, /* P */
    { 0x3E, 0x41, 0x51, 0x21, 0x5E }, /* Q */
    { 0x7F, 0x09, 0x19, 0x29, 0x46 }, /* R */
    { 0x46, 0x49, 0x49, 0x49, 0x31 }, /* S */
    { 0x01, 0x01, 0x7F, 0x01, 0x01 }, /* T */
    { 0x3F, 0x40, 0x40, 0x40, 0x3F }, /* U */
    { 0x1F, 0x20, 0x40, 0x20, 0x1F }, /* V */
    { 0x3F, 0x40, 0x38, 0x40, 0x3F }, /* W */
    { 0x63, 0x14, 0x08, 0x14, 0x63 }, /* X */
    { 0x07, 0x08, 0x70, 0x08, 0x07 }, /* Y */
    { 0x61, 0x51, 0x49, 0x45, 0x43 }, /* Z */
    { 0x00, 0x7F, 0x41, 0x41, 0x00 }, /* [ */
    { 0x02, 0x04, 0x08, 0x10, 0x20 }, /* backslash */
    { 0x00, 0x41, 0x41, 0x7F, 0x00 }, /* ] */
    { 0x04, 0x02, 0x01, 0x02, 0x04 }, /* ^ */
    { 0x40, 0x40, 0x40, 0x40, 0x40 }, /* _ */
    { 0x00, 0x01, 0x02, 0x04, 0x00 }, /* ` */
    { 0x20, 0x54, 0x54, 0x54, 0x78 }, /* a */
    { 0x7F, 0x48, 0x44, 0x44, 0x38 }, /* b */
    { 0x38, 0x44, 0x44, 0x44, 0x20 }, /* c */
    { 0x38, 0x44, 0x44, 0x48, 0x7F }, /* d */
    { 0x38, 0x54, 0x54, 0x54, 0x18 }, /* e */
    { 0x08, 0x7E, 0x09, 0x01, 0x02 }, /* f */
    { 0x0C, 0x52, 0x52, 0x52, 0x3E }, /* g */
    { 0x7F, 0x08, 0x04, 0x04, 0x78 }, /* h */
    { 0x00, 0x44, 0x7D, 0x40, 0x00 }, /* i */
    { 0x20, 0x40, 0x44, 0x3D, 0x00 }, /* j */
    { 0x7F, 0x10, 0x28, 0x44, 0x00 }, /* k */
    { 0x00, 0x41, 0x7F, 0x40, 0x00 }, /* l */
    { 0x7C, 0x04, 0x18, 0x04, 0x78 }, /* m */
    { 0x7C, 0x08, 0x04, 0x04, 0x78 }, /* n */
    { 0x38, 0x44, 0x44, 0x44, 0x38 }, /* o */
    { 0x7C, 0x14, 0x14, 0x14, 0x08 }, /* p */
    { 0x08, 0x14, 0x14, 0x18, 0x7C }, /* q */
    { 0x7C, 0x08, 0x04, 0x04, 0x08 }, /* r */
    { 0x48, 0x54, 0x54, 0x54, 0x20 }, /* s */
    { 0x04, 0x3F, 0x44, 0x40, 0x20 }, /* t */
    { 0x3C, 0x40, 0x40, 0x20, 0x7C }, /* u */
    { 0x1C, 0x20, 0x40, 0x20, 0x1C }, /* v */
    { 0x3C, 0x40, 0x30, 0x40, 0x3C }, /* w */
    { 0x44, 0x28, 0x10, 0x28, 0x44 }, /* x */
    { 0x0C, 0x50, 0x50, 0x50, 0x3C }, /* y */
    { 0x44, 0x64, 0x54, 0x4C, 0x44 }, /* z */
    { 0x00, 0x08, 0x36, 0x41, 0x00 }, /* { */
    { 0x00, 0x00, 0x7F, 0x00, 0x00 }, /* | */
    { 0x00, 0x41, 0x36, 0x08, 0x00 }, /* } */
    { 0x08, 0x04, 0x08, 0x10, 0x08 }  /* ~ */
};

/* 轮询指定 I2C 事件是否到达；每次检查失败递减计数，5000 次耗尽返回 0（超时），到达返回 1。 */
static uint8_t BspOled_WaitEvent(uint32_t event)
{
    uint32_t timeout = OLED_I2C_TIMEOUT;

    while (I2C_CheckEvent(OLED_I2C, event) == ERROR)
    {
        if (--timeout == 0U)
        {
            return 0;
        }
    }

    return 1;
}

/*
 * 一次 I2C 写事务：[START][地址+写][control][data...][STOP]。
 * control=0x00 表示后续字节为 SSD1306 命令；control=0x40 表示后续为显存数据。
 * 空指针/零长度直接返回；任一等待事件超时都发送 STOP 释放总线并返回，不继续发送剩余数据。
 * 这些超时只是放弃本次传输，函数无返回值，调用方无法从接口得知刷新失败。
 */
static void BspOled_Write(uint8_t control, const uint8_t *data, uint16_t length)
{
    uint16_t i;

    if ((data == 0) || (length == 0U))
    {
        return;
    }

    I2C_GenerateSTART(OLED_I2C, ENABLE);
    if (BspOled_WaitEvent(I2C_EVENT_MASTER_MODE_SELECT) == 0U)
    {
        I2C_GenerateSTOP(OLED_I2C, ENABLE);
        return;
    }

    I2C_Send7bitAddress(OLED_I2C, OLED_ADDRESS, I2C_Direction_Transmitter);
    if (BspOled_WaitEvent(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED) == 0U)
    {
        I2C_GenerateSTOP(OLED_I2C, ENABLE);
        return;
    }

    I2C_SendData(OLED_I2C, control);

    for (i = 0; i < length; i++)
    {
        if (BspOled_WaitEvent(I2C_EVENT_MASTER_BYTE_TRANSMITTING) == 0U)
        {
            I2C_GenerateSTOP(OLED_I2C, ENABLE);
            return;
        }
        I2C_SendData(OLED_I2C, data[i]);
    }

    if (BspOled_WaitEvent(I2C_EVENT_MASTER_BYTE_TRANSMITTED) == 0U)
    {
        I2C_GenerateSTOP(OLED_I2C, ENABLE);
        return;
    }

    I2C_GenerateSTOP(OLED_I2C, ENABLE);
}

/* 发送单字节命令（control=0x00），如显示开关。 */
static void BspOled_Command(uint8_t command)
{
    uint8_t data = command;

    BspOled_Write(0x00U, &data, 1U);
}

/* 在同一个控制字节事务中发送“命令+参数”两字节，SSD1306 会把第二字节当作前一命令的数据。 */
static void BspOled_Command2(uint8_t command, uint8_t argument)
{
    uint8_t data[2];

    data[0] = command;
    data[1] = argument;
    BspOled_Write(0x00U, data, 2U);
}

/*
 * OLED 上电初始化：开 GPIOB/I2C1 时钟 -> PB6/PB7 复用开漏 -> I2C 主机 100 kHz ->
 * 延时 100 ms -> 逐条发送 SSD1306 配置命令 -> 清空显存并整屏刷新。
 * 面板几何参数按 128x64 设置；显存初值全 0，因此初始化后显示为清屏状态。
 */
void BspOled_Init(void)
{
    GPIO_InitTypeDef gpio;
    I2C_InitTypeDef i2c;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C1, ENABLE);

    gpio.GPIO_Pin = GPIO_Pin_6 | GPIO_Pin_7;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode = GPIO_Mode_AF_OD;
    GPIO_Init(GPIOB, &gpio);

    I2C_DeInit(OLED_I2C);
    i2c.I2C_Mode = I2C_Mode_I2C;
    i2c.I2C_DutyCycle = I2C_DutyCycle_2;
    i2c.I2C_OwnAddress1 = 0x00U;
    i2c.I2C_Ack = I2C_Ack_Enable;
    i2c.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    i2c.I2C_ClockSpeed = OLED_I2C_CLOCK;
    I2C_Init(OLED_I2C, &i2c);
    I2C_Cmd(OLED_I2C, ENABLE);

    SysTick_DelayMs(100U);

    /* SSD1306 初始化序列：先关显示再配置时钟、复用率、偏移、扫描方向和电荷泵，最后开显示。
     * 以下保留原有英文速记，分别对应各命令寄存器的作用。 */
    BspOled_Command(0xAEU);              /* display off */
    BspOled_Command2(0xD5U, 0x80U);      /* clock divide */
    BspOled_Command2(0xA8U, 0x3FU);      /* multiplex ratio */
    BspOled_Command2(0xD3U, 0x00U);      /* display offset */
    BspOled_Command(0x40U);              /* start line */
    BspOled_Command2(0x8DU, 0x14U);      /* charge pump */
    BspOled_Command2(0x20U, 0x02U);      /* page addressing */
    BspOled_Command(0xA1U);              /* segment remap */
    BspOled_Command(0xC8U);              /* COM scan direction */
    BspOled_Command2(0xDAU, 0x12U);      /* COM pins */
    BspOled_Command2(0x81U, 0xCFU);      /* contrast */
    BspOled_Command2(0xD9U, 0xF1U);      /* pre-charge */
    BspOled_Command2(0xDBU, 0x40U);      /* VCOMH */
    BspOled_Command(0xA4U);              /* resume display */
    BspOled_Command(0xA6U);              /* normal display */
    BspOled_Command(0xAFU);              /* display on */

    memset(s_framebuffer, 0, sizeof(s_framebuffer));
    BspOled_Refresh();
}

/* 面板显示开关只影响“是否点亮”，不修改 s_framebuffer，也不改变 App 的熄屏计时状态。 */
void BspOled_DisplayOn(void)
{
    BspOled_Command(0xAFU);
}

/* 关显示命令 0xAE：关闭面板驱动输出，显存内容仍在；再次 DisplayOn 可恢复原画面。 */
void BspOled_DisplayOff(void)
{
    BspOled_Command(0xAEU);
}

/* 仅清空内存显存，不访问 I2C；需要下一次 Refresh 才同步到屏幕。 */
void BspOled_Clear(void)
{
    memset(s_framebuffer, 0, sizeof(s_framebuffer));
}

/*
 * 将整块 RAM 显存同步到 OLED。对每个 page：
 *   0xB0+page 选择页地址；0x00/0x10 分别把列地址低/高 4 位设为 0（起始列 0）；
 *   再以 control=0x40 连续写入本页 128 字节 GDDRAM 数据。
 * 每页独立加页/列定位命令，因此无需开启自动页递增；阻塞直到写事务结束或超时放弃。
 */
void BspOled_Refresh(void)
{
    uint8_t page;

    for (page = 0; page < 8U; page++)
    {
        BspOled_Command((uint8_t)(0xB0U + page)); /* 设置页起始地址：0xB0~0xB7 对应 page 0~7。 */
        BspOled_Command(0x00U);                   /* 列起始地址低 4 位 = 0。 */
        BspOled_Command(0x10U);                   /* 列起始地址高 4 位 = 0，合起来从第 0 列开始。 */
        BspOled_Write(0x40U, &s_framebuffer[page][0], 128U); /* 0x40：后续为显存数据，整页 128 列。 */
    }
}

/*
 * 将 ASCII 文本绘制到本地显存的指定页，不立即刷新面板，也不清除本页其他区域。
 * 坐标：x 为起始列（0~127），page 为页号（0~7）；每写一个字符横向占 6 列：
 * 5 列字形来自 s_font，其后第 6 列写 0x00 作为字符间距。纵向上字符占本页低 7 位。
 * 超出可打印 ASCII 范围的字节回退为 '?'；到右边界即停止，不自动换行到下一页。
 * str==NULL 或 page>=8 直接返回；x>=128 时循环条件不成立，不写任何像素。
 */
void BspOled_ShowString(uint8_t x, uint8_t page, const char *str)
{
    uint16_t position;
    uint8_t index;
    uint8_t col;

    if ((str == 0) || (page >= 8U))
    {
        return;
    }

    position = x;

    while ((*str != '\0') && (position < 128U))
    {
        /* 可打印 ASCII 直接作为字库下标；其余（含中文的多字节 UTF-8）统一显示为 '?'。 */
        if ((*str >= 0x20) && (*str <= 0x7E))
        {
            index = (uint8_t)(*str - 0x20);
        }
        else
        {
            index = (uint8_t)('?' - 0x20);
        }

        /* 写入 5 列字形；右边界处逐列判断，超出 128 列的部分裁掉，不能越界写显存。 */
        for (col = 0; col < 5U; col++)
        {
            if ((position + col) < 128U)
            {
                s_framebuffer[page][position + col] = s_font[index][col];
            }
        }

        /* 字形右侧补一列全 0 的空列作间隔，同样检查右边界；随后前进 6 列处理下一字符。 */
        if ((position + 5U) < 128U)
        {
            s_framebuffer[page][position + 5U] = 0x00U;
        }

        position += 6U;
        str++;
    }
}

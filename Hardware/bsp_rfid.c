/*
 * bsp_rfid.c - MFRC522 读卡芯片的 SPI1 位操作与 ISO14443-A 寻卡
 * 硬件连接：PA4=NSS(软件片选)、PA5=SCK、PA6=MISO、PA7=MOSI、PB15=RST；
 * SPI1 主机、8 位、MSB 先行、CPOL=0/CPHA=1，波特率预分频 16，不配置硬件 CRC。
 * 模块 IRQ 引脚未接入 MCU，命令完成靠轮询 ComIrqReg 与 SysTick 25 ms 超时；
 * 读卡流程仅支持单张 4 字节 UID 卡：REQA 唤醒 -> ANTICOLL 防冲突 -> 校验 BCC。
 */
#include "stm32f10x.h"
#include "bsp_rfid.h"
#include "sys_tick.h"

/* MFRC522 register addresses. */
/* 寄存器地址为 6 位（0x00~0x3F），SPI 传输时另行左移并拼读写方向位。 */
#define RC522_REG_COMMAND        0x01
#define RC522_REG_COM_IEN        0x02
#define RC522_REG_COM_IRQ        0x04
#define RC522_REG_DIV_IRQ        0x05
#define RC522_REG_ERROR          0x06
#define RC522_REG_STATUS2        0x08
#define RC522_REG_FIFO_DATA      0x09
#define RC522_REG_FIFO_LEVEL     0x0A
#define RC522_REG_CONTROL        0x0C
#define RC522_REG_BIT_FRAMING    0x0D
#define RC522_REG_COLL           0x0E
#define RC522_REG_MODE           0x11
#define RC522_REG_TX_MODE        0x12
#define RC522_REG_RX_MODE        0x13
#define RC522_REG_TX_CONTROL     0x14
#define RC522_REG_TX_AUTO        0x15
#define RC522_REG_TX_SEL         0x16
#define RC522_REG_RX_SEL         0x17
#define RC522_REG_RX_THRESHOLD   0x18
#define RC522_REG_DEMOD          0x19
#define RC522_REG_T_MODE         0x2A
#define RC522_REG_T_PRESCALER    0x2B
#define RC522_REG_T_RELOAD_H     0x2C
#define RC522_REG_T_RELOAD_L     0x2D
#define RC522_REG_VERSION        0x37

/* CommandReg 的软复位/空闲/收发命令码。 */
#define RC522_CMD_IDLE           0x00
#define RC522_CMD_TRANSCEIVE     0x0C
#define RC522_CMD_RESETPHASE     0x0F

/* PICC（卡）命令：REQA 请求闲置卡；0x93、0x20 为防冲突第一级的命令字节与 NVB 参数。 */
#define RC522_PICC_REQA          0x26
#define RC522_PICC_ANTICOLL      0x93
#define RC522_PICC_ANTICOLL_NVB  0x20

/* RC522 pins: PA4 NSS, PA5 SCK, PA6 MISO, PA7 MOSI, PB15 RST. */
/* 软件片选：NSS 拉低选中芯片，一次寄存器/ FIFO 访问期间保持低电平。 */
#define RC522_CS_LOW()           GPIO_ResetBits(GPIOA, GPIO_Pin_4)
#define RC522_CS_HIGH()          GPIO_SetBits(GPIOA, GPIO_Pin_4)

/* SPI1 全双工交换一个字节：先等发送缓冲空并写入，再等接收非空并读回。 */
static uint8_t RC522_SpiTransfer(uint8_t data)
{
    while (SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_TXE) == RESET)
    {
    }

    SPI_I2S_SendData(SPI1, data);

    while (SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_RXNE) == RESET)
    {
    }

    return (uint8_t)SPI_I2S_ReceiveData(SPI1);
}

/*
 * 寄存器地址帧格式：地址左移 1 位占 bit6~1，bit7=1 表示读，最高位之外的地址掩码 0x7E。
 * 发送地址字节后补发 0x00 产生时钟，从 MISO 读回寄存器值；结束时释放片选。
 */
static uint8_t RC522_ReadReg(uint8_t address)
{
    uint8_t value;

    RC522_CS_LOW();
    (void)RC522_SpiTransfer((uint8_t)(((address << 1) & 0x7E) | 0x80));
    value = RC522_SpiTransfer(0x00U);
    RC522_CS_HIGH();

    return value;
}

/* 写寄存器：地址左移 1 位且 bit7=0，随后紧跟一个数据字节。 */
static void RC522_WriteReg(uint8_t address, uint8_t value)
{
    RC522_CS_LOW();
    (void)RC522_SpiTransfer((uint8_t)((address << 1) & 0x7E));
    (void)RC522_SpiTransfer(value);
    RC522_CS_HIGH();
}

/* 读-改-写：把指定寄存器中 mask 对应的位置 1，其余位保持。 */
static void RC522_SetBitMask(uint8_t address, uint8_t mask)
{
    uint8_t value = RC522_ReadReg(address);

    RC522_WriteReg(address, (uint8_t)(value | mask));
}

/* 读-改-写：把 mask 对应的位清 0；使用按位取反后的掩码，不影响其他位。 */
static void RC522_ClearBitMask(uint8_t address, uint8_t mask)
{
    uint8_t value = RC522_ReadReg(address);

    RC522_WriteReg(address, (uint8_t)(value & (uint8_t)(~mask)));
}

/* 仅当 TxControlReg 的驱动位（bit0/1）都未开启时置位两者，使能天线输出。 */
static void RC522_AntennaOn(void)
{
    uint8_t value = RC522_ReadReg(RC522_REG_TX_CONTROL);

    if ((value & 0x03U) == 0U)
    {
        RC522_SetBitMask(RC522_REG_TX_CONTROL, 0x03U);
    }
}

/*
 * 执行一次卡片收发事务。send/send_len 为待发送帧，back/back_max 为接收缓冲及容量。
 * 返回值：1 收到数据并已拷入 back；0 超时、通信错误、FIFO 无数据或未收到数据。
 * 注意：*back_len 是“有效位数”而非字节数。无帧尾残余位时等于 fifo_level*8；
 * 有残余位（ControlReg 低 3 位非 0）时为 (fifo_level-1)*8 + 残余位数。
 * 调用方给出的是初始容量 back_max，本函数不会写入超过该数量的字节。
 */
static uint8_t RC522_ToCard(const uint8_t *send, uint8_t send_len,
                            uint8_t *back, uint8_t *back_len,
                            uint8_t back_max)
{
    uint8_t i;
    uint8_t irq;
    uint8_t error;
    uint8_t fifo_level;
    uint8_t last_bits;
    uint8_t received;
    uint32_t start;

    /* 准备一次新事务：开中断源、清中断标志与 FIFO 残留（FIFOLvl 写 bit7），先让命令空闲。 */
    RC522_WriteReg(RC522_REG_COM_IEN, 0x77U);
    RC522_ClearBitMask(RC522_REG_COM_IRQ, 0x80U);
    RC522_SetBitMask(RC522_REG_FIFO_LEVEL, 0x80U);
    RC522_WriteReg(RC522_REG_COMMAND, RC522_CMD_IDLE);

    /* 把待发送帧按字节写入 FIFO，再启动收发命令，并通过 BitFramingReg 的 StartSend 位触发。 */
    for (i = 0; i < send_len; i++)
    {
        RC522_WriteReg(RC522_REG_FIFO_DATA, send[i]);
    }

    RC522_WriteReg(RC522_REG_COMMAND, RC522_CMD_TRANSCEIVE);
    RC522_SetBitMask(RC522_REG_BIT_FRAMING, 0x80U);

    /* 轮询等待接收完成；有中断标志或达到 25 ms 超时即退出。无符号差值可跨毫秒计数回绕。 */
    start = SysTick_GetMs();
    irq = 0;
    do
    {
        irq = RC522_ReadReg(RC522_REG_COM_IRQ);
        if ((irq & 0x01U) != 0U)
        {
            break;
        }
    } while (((irq & 0x30U) == 0U) && ((uint32_t)(SysTick_GetMs() - start) < 25U));

    RC522_ClearBitMask(RC522_REG_BIT_FRAMING, 0x80U); /* 无论成败都撤销 StartSend，恢复帧配置。 */

    /* 未观察到帧结束/收发完成标志：多为卡片未响应或通信超时。 */
    if ((irq & 0x30U) == 0U)
    {
        return 0;
    }

    /* 检查 ErrorReg 中的协议/奇偶/冲突/CRC 等错误位，有任何错误则丢弃本次接收结果。 */
    error = RC522_ReadReg(RC522_REG_ERROR);
    if ((error & 0x1BU) != 0U)
    {
        return 0;
    }

    fifo_level = RC522_ReadReg(RC522_REG_FIFO_LEVEL);
    if (fifo_level == 0U)
    {
        *back_len = 0; /* 没有可用负载，显式清零长度。 */
        return 0;
    }

    /* ControlReg 低 3 位保存最后一个字节的有效位数；非 0 表示 FIFO 最后一字节只有部分位有效。 */
    last_bits = (uint8_t)(RC522_ReadReg(RC522_REG_CONTROL) & 0x07U);
    if (last_bits != 0U)
    {
        received = (uint8_t)(fifo_level - 1U);
        *back_len = (uint8_t)((received * 8U) + last_bits);
    }
    else
    {
        *back_len = (uint8_t)(fifo_level * 8U);
    }

    /* FIFO 中的完整字节数可能多于调用方容量：只拷前 received 字节，但位长度仍按硬件实际值报告。 */
    received = fifo_level;
    if (received > back_max)
    {
        received = back_max;
    }

    for (i = 0; i < received; i++)
    {
        back[i] = RC522_ReadReg(RC522_REG_FIFO_DATA);
    }

    return 1;
}

/*
 * 初始化 RC522：GPIO/SPI1 时钟与引脚 -> 硬件复位时序 -> 配置 SPI 主机 -> 软复位芯片 ->
 * 写入定时器/调制/帧格式等寄存器 -> 打开天线。之后即可调用 BspRfid_ReadUid 轮询。
 */
void BspRfid_Init(void)
{
    GPIO_InitTypeDef gpio;
    SPI_InitTypeDef spi;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB |
                           RCC_APB2Periph_SPI1 | RCC_APB2Periph_AFIO, ENABLE);

    /* NSS (SDA) and RST are software controlled GPIO outputs. */
    gpio.GPIO_Pin = GPIO_Pin_4;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_15;
    GPIO_Init(GPIOB, &gpio);

    /* SCK and MOSI are alternate-function outputs, MISO is input. */
    gpio.GPIO_Pin = GPIO_Pin_5 | GPIO_Pin_7;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_6;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);

    /* 先取消片选，再在 RST 引脚给出低→高脉冲（各保持 5 ms）完成硬件复位，之后释放片选。 */
    RC522_CS_HIGH();
    GPIO_ResetBits(GPIOB, GPIO_Pin_15);
    SysTick_DelayMs(5U);
    GPIO_SetBits(GPIOB, GPIO_Pin_15);
    SysTick_DelayMs(5U);

    /* SPI1 主机：两线全双工、8 位、CPOL=0（空闲低）、CPHA=1Edge（第一沿采样）、软件 NSS、MSB 先行。
     * 72 MHz PCLK2 经 16 分频约 4.5 MHz；RC522 上限 10 MHz。硬件 CRC 本驱动不使用。 */
    SPI_I2S_DeInit(SPI1);
    spi.SPI_Direction = SPI_Direction_2Lines_FullDuplex;
    spi.SPI_Mode = SPI_Mode_Master;
    spi.SPI_DataSize = SPI_DataSize_8b;
    spi.SPI_CPOL = SPI_CPOL_Low;
    spi.SPI_CPHA = SPI_CPHA_1Edge;
    spi.SPI_NSS = SPI_NSS_Soft;
    spi.SPI_BaudRatePrescaler = SPI_BaudRatePrescaler_16;
    spi.SPI_FirstBit = SPI_FirstBit_MSB;
    spi.SPI_CRCPolynomial = 7U;
    SPI_Init(SPI1, &spi);
    SPI_Cmd(SPI1, ENABLE);

    /* 软复位命令后等 5 ms，使内部状态机稳定。 */
    RC522_WriteReg(RC522_REG_COMMAND, RC522_CMD_RESETPHASE);
    SysTick_DelayMs(5U);

    /* 写入芯片初始化参数：内部定时器、Modem 发送/接收增益与解调、超时、帧格式（106 kbps ISO14443-A）。 */
    RC522_WriteReg(RC522_REG_T_MODE, 0x8DU);
    RC522_WriteReg(RC522_REG_T_PRESCALER, 0x3EU);
    RC522_WriteReg(RC522_REG_T_RELOAD_L, 30U);
    RC522_WriteReg(RC522_REG_T_RELOAD_H, 0U);
    RC522_WriteReg(RC522_REG_TX_AUTO, 0x40U);
    RC522_WriteReg(RC522_REG_MODE, 0x3DU);
    RC522_WriteReg(RC522_REG_BIT_FRAMING, 0x07U);
    RC522_WriteReg(RC522_REG_COLL, 0x80U);
    RC522_WriteReg(RC522_REG_STATUS2, 0x00U);

    RC522_AntennaOn(); /* 初始化最后一步打开射频场；未开天线时卡片不会被唤醒。 */
}

/*
 * 单卡寻卡并读取 UID。返回 1 成功，0 失败；成功时才写 uid[0..3]。
 * 复用 buffer 作为收发缓冲：先发 1 字节 REQA，再发 2 字节防冲突命令并接收 5 字节（UID+BCC）。
 * 仅支持 4 字节 UID（单级防冲突），不处理 7/10 字节 UID，也不执行选卡/HALT。
 */
uint8_t BspRfid_ReadUid(uint8_t uid[4])
{
    uint8_t buffer[5];
    uint8_t response_len;
    uint8_t check;
    uint8_t i;

    if (uid == 0)
    {
        return 0;
    }

    /* Send REQA and expect a two-byte ATQA response.
     * REQA 是短帧，仅低 7 位有效（BitFraming=0x07）；成功响应的位长度至少 16（2 字节 ATQA）。 */
    buffer[0] = RC522_PICC_REQA;
    RC522_WriteReg(RC522_REG_BIT_FRAMING, 0x07U);
    response_len = 0;
    if (RC522_ToCard(buffer, 1U, buffer, &response_len, sizeof(buffer)) == 0U)
    {
        return 0;
    }
    if (response_len < 16U)
    {
        return 0;
    }

    /* Anticollision returns 4 UID bytes plus a BCC byte.
     * 防冲突帧使用完整字节（BitFraming=0x00），发送 {0x93,0x20}；至少 40 位才可能包含 5 字节。 */
    buffer[0] = RC522_PICC_ANTICOLL;
    buffer[1] = RC522_PICC_ANTICOLL_NVB;
    RC522_WriteReg(RC522_REG_BIT_FRAMING, 0x00U);
    response_len = 0;
    if (RC522_ToCard(buffer, 2U, buffer, &response_len, sizeof(buffer)) == 0U)
    {
        return 0;
    }
    if (response_len < 40U)
    {
        return 0;
    }

    /* BCC（第 5 字节）= 前 4 个 UID 字节的异或；不符说明帧损坏或并非合法 4 字节 UID。 */
    check = 0;
    for (i = 0; i < 4U; i++)
    {
        check ^= buffer[i];
    }

    if (check != buffer[4])
    {
        return 0;
    }

    /* 校验通过后才把 UID 写回调用方，避免暴露未经验证的部分数据。 */
    for (i = 0; i < 4U; i++)
    {
        uid[i] = buffer[i];
    }

    return 1;
}

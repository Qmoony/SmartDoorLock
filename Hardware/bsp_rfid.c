#include "stm32f10x.h"
#include "bsp_rfid.h"
#include "sys_tick.h"

/* MFRC522 register addresses. */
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

#define RC522_CMD_IDLE           0x00
#define RC522_CMD_TRANSCEIVE     0x0C
#define RC522_CMD_RESETPHASE     0x0F

#define RC522_PICC_REQA          0x26
#define RC522_PICC_ANTICOLL      0x93
#define RC522_PICC_ANTICOLL_NVB  0x20

/* RC522 pins: PA4 NSS, PA5 SCK, PA6 MISO, PA7 MOSI, PB15 RST. */
#define RC522_CS_LOW()           GPIO_ResetBits(GPIOA, GPIO_Pin_4)
#define RC522_CS_HIGH()          GPIO_SetBits(GPIOA, GPIO_Pin_4)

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

static uint8_t RC522_ReadReg(uint8_t address)
{
    uint8_t value;

    RC522_CS_LOW();
    (void)RC522_SpiTransfer((uint8_t)(((address << 1) & 0x7E) | 0x80));
    value = RC522_SpiTransfer(0x00U);
    RC522_CS_HIGH();

    return value;
}

static void RC522_WriteReg(uint8_t address, uint8_t value)
{
    RC522_CS_LOW();
    (void)RC522_SpiTransfer((uint8_t)((address << 1) & 0x7E));
    (void)RC522_SpiTransfer(value);
    RC522_CS_HIGH();
}

static void RC522_SetBitMask(uint8_t address, uint8_t mask)
{
    uint8_t value = RC522_ReadReg(address);

    RC522_WriteReg(address, (uint8_t)(value | mask));
}

static void RC522_ClearBitMask(uint8_t address, uint8_t mask)
{
    uint8_t value = RC522_ReadReg(address);

    RC522_WriteReg(address, (uint8_t)(value & (uint8_t)(~mask)));
}

static void RC522_AntennaOn(void)
{
    uint8_t value = RC522_ReadReg(RC522_REG_TX_CONTROL);

    if ((value & 0x03U) == 0U)
    {
        RC522_SetBitMask(RC522_REG_TX_CONTROL, 0x03U);
    }
}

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

    RC522_WriteReg(RC522_REG_COM_IEN, 0x77U);
    RC522_ClearBitMask(RC522_REG_COM_IRQ, 0x80U);
    RC522_SetBitMask(RC522_REG_FIFO_LEVEL, 0x80U);
    RC522_WriteReg(RC522_REG_COMMAND, RC522_CMD_IDLE);

    for (i = 0; i < send_len; i++)
    {
        RC522_WriteReg(RC522_REG_FIFO_DATA, send[i]);
    }

    RC522_WriteReg(RC522_REG_COMMAND, RC522_CMD_TRANSCEIVE);
    RC522_SetBitMask(RC522_REG_BIT_FRAMING, 0x80U);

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

    RC522_ClearBitMask(RC522_REG_BIT_FRAMING, 0x80U);

    if ((irq & 0x30U) == 0U)
    {
        return 0;
    }

    error = RC522_ReadReg(RC522_REG_ERROR);
    if ((error & 0x1BU) != 0U)
    {
        return 0;
    }

    fifo_level = RC522_ReadReg(RC522_REG_FIFO_LEVEL);
    if (fifo_level == 0U)
    {
        *back_len = 0;
        return 0;
    }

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

    RC522_CS_HIGH();
    GPIO_ResetBits(GPIOB, GPIO_Pin_15);
    SysTick_DelayMs(5U);
    GPIO_SetBits(GPIOB, GPIO_Pin_15);
    SysTick_DelayMs(5U);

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

    RC522_WriteReg(RC522_REG_COMMAND, RC522_CMD_RESETPHASE);
    SysTick_DelayMs(5U);

    RC522_WriteReg(RC522_REG_T_MODE, 0x8DU);
    RC522_WriteReg(RC522_REG_T_PRESCALER, 0x3EU);
    RC522_WriteReg(RC522_REG_T_RELOAD_L, 30U);
    RC522_WriteReg(RC522_REG_T_RELOAD_H, 0U);
    RC522_WriteReg(RC522_REG_TX_AUTO, 0x40U);
    RC522_WriteReg(RC522_REG_MODE, 0x3DU);
    RC522_WriteReg(RC522_REG_BIT_FRAMING, 0x07U);
    RC522_WriteReg(RC522_REG_COLL, 0x80U);
    RC522_WriteReg(RC522_REG_STATUS2, 0x00U);

    RC522_AntennaOn();
}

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

    /* Send REQA and expect a two-byte ATQA response. */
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

    /* Anticollision returns 4 UID bytes plus a BCC byte. */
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

    check = 0;
    for (i = 0; i < 4U; i++)
    {
        check ^= buffer[i];
    }

    if (check != buffer[4])
    {
        return 0;
    }

    for (i = 0; i < 4U; i++)
    {
        uid[i] = buffer[i];
    }

    return 1;
}

#include "stm32f10x.h"
#include "bsp_as608.h"
#include "sys_uart.h"
#include "sys_tick.h"

#define AS608_HEADER_0 0xEFU
#define AS608_HEADER_1 0x01U
#define AS608_TYPE_COMMAND 0x01U
#define AS608_TYPE_RESPONSE 0x07U
#define AS608_ADDRESS 0xFFFFFFFFUL

#define AS608_CMD_GET_IMAGE 0x01U
#define AS608_CMD_IMAGE2TZ 0x02U
#define AS608_CMD_SEARCH 0x04U
#define AS608_CMD_REG_MODEL 0x05U
#define AS608_CMD_STORE_MODEL 0x06U
#define AS608_CMD_DELETE_MODEL 0x0CU
#define AS608_CMD_VERIFY_PASSWORD 0x13U

#define AS608_BUFFER_SIZE 64U

static uint8_t s_available = 0;

static uint8_t BspAs608_Command(uint8_t instruction,
                                const uint8_t *parameters,
                                uint8_t parameter_count,
                                uint8_t *confirmation,
                                uint8_t *response,
                                uint8_t *response_length,
                                uint32_t timeout_ms)
{
    uint8_t tx[AS608_BUFFER_SIZE];
    uint8_t rx[AS608_BUFFER_SIZE];
    uint8_t rx_count = 0;
    uint8_t byte;
    uint8_t i;
    uint16_t package_length;
    uint16_t total_length;
    uint16_t checksum;
    uint16_t received_checksum;
    uint8_t data_length;
    uint8_t response_capacity;
    uint32_t start;

    if (parameter_count > 16U)
    {
        return 0;
    }

    response_capacity = *response_length;

    tx[0] = AS608_HEADER_0;
    tx[1] = AS608_HEADER_1;
    tx[2] = 0xFFU;
    tx[3] = 0xFFU;
    tx[4] = 0xFFU;
    tx[5] = 0xFFU;
    tx[6] = AS608_TYPE_COMMAND;
    package_length = (uint16_t)(parameter_count + 3U);
    tx[7] = (uint8_t)((package_length >> 8) & 0xFFU);
    tx[8] = (uint8_t)(package_length & 0xFFU);
    tx[9] = instruction;

    for (i = 0; i < parameter_count; i++)
    {
        tx[10U + i] = parameters[i];
    }

    checksum = 0;
    for (i = 6U; i < (uint8_t)(10U + parameter_count); i++)
    {
        checksum = (uint16_t)(checksum + tx[i]);
    }

    total_length = (uint16_t)(12U + parameter_count);
    tx[10U + parameter_count] = (uint8_t)((checksum >> 8) & 0xFFU);
    tx[11U + parameter_count] = (uint8_t)(checksum & 0xFFU);

    SysUart_Flush(&SysUart2);
    SysUart_SendBuffer(&SysUart2, tx, total_length);

    *response_length = 0;
    *confirmation = 0xFFU;
    package_length = 0;
    total_length = 0;
    start = SysTick_GetMs();

    while ((uint32_t)(SysTick_GetMs() - start) < timeout_ms)
    {
        while (SysUart_ReadByte(&SysUart2, &byte) != 0U)
        {
            if (rx_count == 0U)
            {
                if (byte == AS608_HEADER_0)
                {
                    rx[0] = byte;
                    rx_count = 1U;
                }
                continue;
            }

            if (rx_count == 1U)
            {
                if (byte == AS608_HEADER_1)
                {
                    rx[1] = byte;
                    rx_count = 2U;
                }
                else if (byte == AS608_HEADER_0)
                {
                    rx[0] = AS608_HEADER_0;
                    rx_count = 1U;
                }
                else
                {
                    rx_count = 0U;
                }
                continue;
            }

            if (rx_count >= AS608_BUFFER_SIZE)
            {
                return 0;
            }

            rx[rx_count] = byte;
            rx_count++;

            if (rx_count == 9U)
            {
                package_length = (uint16_t)(((uint16_t)rx[7] << 8) | rx[8]);
                if ((package_length < 3U) ||
                    (package_length > (uint16_t)(AS608_BUFFER_SIZE - 9U)))
                {
                    return 0;
                }
                total_length = (uint16_t)(9U + package_length);
            }

            if ((rx_count >= 9U) && (rx_count == total_length))
            {
                if ((rx[0] != AS608_HEADER_0) || (rx[1] != AS608_HEADER_1) ||
                    (rx[6] != AS608_TYPE_RESPONSE))
                {
                    return 0;
                }

                checksum = 0;
                for (i = 6U; i < (uint8_t)(rx_count - 2U); i++)
                {
                    checksum = (uint16_t)(checksum + rx[i]);
                }
                received_checksum = (uint16_t)(((uint16_t)rx[rx_count - 2U] << 8) |
                                               rx[rx_count - 1U]);
                if (checksum != received_checksum)
                {
                    return 0;
                }

                *confirmation = rx[9];
                data_length = (uint8_t)(package_length - 3U);
                if (data_length > response_capacity)
                {
                    data_length = response_capacity;
                }
                for (i = 0; i < data_length; i++)
                {
                    response[i] = rx[10U + i];
                }
                *response_length = data_length;
                return 1;
            }
        }
    }

    return 0;
}

static uint8_t BspAs608_VerifyPassword(void)
{
    uint8_t parameters[4];
    uint8_t confirmation;
    uint8_t response[4];
    uint8_t response_length;
    uint8_t result;

    parameters[0] = 0;
    parameters[1] = 0;
    parameters[2] = 0;
    parameters[3] = 0;
    response_length = sizeof(response);
    result = BspAs608_Command(AS608_CMD_VERIFY_PASSWORD, parameters, 4U,
                              &confirmation, response, &response_length, 300U);
    if ((result != 0U) && (confirmation == 0x00U))
    {
        return 1;
    }

    return 0;
}

uint8_t BspAs608_Init(void)
{
    SysTick_DelayMs(100U);
    s_available = BspAs608_VerifyPassword();
    return s_available;
}

uint8_t BspAs608_IsAvailable(void)
{
    return s_available;
}

uint8_t BspAs608_GetImage(void)
{
    uint8_t confirmation;
    uint8_t response[4];
    uint8_t response_length;
    uint8_t result;

    if (s_available == 0U)
    {
        return 0;
    }

    response_length = sizeof(response);
    result = BspAs608_Command(AS608_CMD_GET_IMAGE, 0, 0U,
                              &confirmation, response, &response_length, 300U);
    if ((result != 0U) && (confirmation == 0x00U))
    {
        return 1;
    }

    return 0;
}

uint8_t BspAs608_Image2Tz(uint8_t buffer)
{
    uint8_t parameters[1];
    uint8_t confirmation;
    uint8_t response[4];
    uint8_t response_length;
    uint8_t result;

    if (s_available == 0U)
    {
        return 0;
    }

    parameters[0] = buffer;
    response_length = sizeof(response);
    result = BspAs608_Command(AS608_CMD_IMAGE2TZ, parameters, 1U,
                              &confirmation, response, &response_length, 1000U);
    if ((result != 0U) && (confirmation == 0x00U))
    {
        return 1;
    }

    return 0;
}

uint8_t BspAs608_Search(uint16_t *page, uint16_t *score)
{
    uint8_t parameters[5];
    uint8_t confirmation;
    uint8_t response[8];
    uint8_t response_length;
    uint8_t result;

    if ((s_available == 0U) || (page == 0) || (score == 0))
    {
        return 0;
    }

    parameters[0] = 1U;
    parameters[1] = 0x00U;
    parameters[2] = 0x00U;
    parameters[3] = 0x01U;
    parameters[4] = 0x2CU;

    response_length = sizeof(response);
    result = BspAs608_Command(AS608_CMD_SEARCH, parameters, 5U,
                              &confirmation, response, &response_length, 1000U);
    if ((result != 0U) && (confirmation == 0x00U) && (response_length >= 4U))
    {
        *page = (uint16_t)(((uint16_t)response[0] << 8) | response[1]);
        *score = (uint16_t)(((uint16_t)response[2] << 8) | response[3]);
        return 1;
    }

    return 0;
}

uint8_t BspAs608_RegModel(void)
{
    uint8_t confirmation;
    uint8_t response[4];
    uint8_t response_length;
    uint8_t result;

    if (s_available == 0U)
    {
        return 0;
    }

    response_length = sizeof(response);
    result = BspAs608_Command(AS608_CMD_REG_MODEL, 0, 0U,
                              &confirmation, response, &response_length, 1000U);
    if ((result != 0U) && (confirmation == 0x00U))
    {
        return 1;
    }

    return 0;
}

uint8_t BspAs608_StoreModel(uint16_t page)
{
    uint8_t parameters[3];
    uint8_t confirmation;
    uint8_t response[4];
    uint8_t response_length;
    uint8_t result;

    if (s_available == 0U)
    {
        return 0;
    }

    parameters[0] = 1U;
    parameters[1] = (uint8_t)((page >> 8) & 0xFFU);
    parameters[2] = (uint8_t)(page & 0xFFU);

    response_length = sizeof(response);
    result = BspAs608_Command(AS608_CMD_STORE_MODEL, parameters, 3U,
                              &confirmation, response, &response_length, 1000U);
    if ((result != 0U) && (confirmation == 0x00U))
    {
        return 1;
    }

    return 0;
}

uint8_t BspAs608_DeleteModel(uint16_t page, uint16_t count)
{
    uint8_t parameters[4];
    uint8_t confirmation;
    uint8_t response[4];
    uint8_t response_length;
    uint8_t result;

    if (s_available == 0U)
    {
        return 0;
    }

    parameters[0] = (uint8_t)((page >> 8) & 0xFFU);
    parameters[1] = (uint8_t)(page & 0xFFU);
    parameters[2] = (uint8_t)((count >> 8) & 0xFFU);
    parameters[3] = (uint8_t)(count & 0xFFU);

    response_length = sizeof(response);
    result = BspAs608_Command(AS608_CMD_DELETE_MODEL, parameters, 4U,
                              &confirmation, response, &response_length, 1000U);
    if ((result != 0U) && (confirmation == 0x00U))
    {
        return 1;
    }

    return 0;
}

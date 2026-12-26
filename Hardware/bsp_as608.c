/*
 * bsp_as608.c - AS608 指纹模块串口命令/应答协议
 * 帧格式：EF 01 FF FF FF FF 07 lenH lenL payload... sumH sumL
 *   - EF 01 为帧头，FF FF FF FF 为默认广播地址，07 表示后续为数据包；
 *   - len = payload 字节数 + 2（校验和），高字节在前；
 *   - 命令 payload = 指令码 + 参数（0~16 字节）；应答 payload = 确认码 + 返回数据；
 *   - 校验和从类型字节 0x07 起累加到 payload 末尾（含确认码/数据），取低 16 位，大端发送。
 * 确认码 0x00 才表示模块执行成功；链路超时/校验错/格式错由本层返回 0。
 * 所有收发经 USART2（57600 8N1），每次命令前清空接收队列，再用 SysTick 轮询超时。
 */
#include "stm32f10x.h"
#include "bsp_as608.h"
#include "sys_uart.h"
#include "sys_tick.h"

/* 帧头、包类型与模块默认地址。 */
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

#define AS608_BUFFER_SIZE 64U /* 发送与接收帧缓冲的字节数，决定单帧最大长度。 */

/* 最近一次初始化握手的结果：1 表示口令验证通过、模块在线；0 表示不可用。 */
static uint8_t s_available = 0;

/*
 * 内部通用命令事务：组命令帧 -> 清 RX -> 发送 -> 在 timeout_ms 内按状态机收应答。
 * 参数：
 *   instruction       指令码；parameters/parameter_count 为附加参数，最多 16 字节。
 *   confirmation      输出模块确认码；发包后先置 0xFF，收到合法帧后填应答 rx[9]。
 *   response          输出数据缓冲；response_length 是“入参容量/出参实际拷贝字节数”。
 *   timeout_ms        从发送结束起等待完整应答的毫秒数。
 * 返回：1 表示收到帧头正确、类型 0x07、长度合法且校验和匹配的应答帧；否则 0。
 * 返回 1 只代表通信层成功，具体指令是否执行成功仍须看 *confirmation == 0x00。
 */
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

    /* 发送帧总长 12+parameter_count，缓冲 64，因此先限制参数不超过 16 字节。 */
    if (parameter_count > 16U)
    {
        return 0;
    }

    response_capacity = *response_length; /* 在改写输出长度前保存调用方接收容量。 */

    /* 组装帧头、地址、包类型和长度；package_length 只计指令、参数与 2 字节校验和。 */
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

    /* 校验范围从包类型 tx[6] 到最后一个参数字节（含指令 tx[9]），只保留累加和低 16 位。 */
    checksum = 0;
    for (i = 6U; i < (uint8_t)(10U + parameter_count); i++)
    {
        checksum = (uint16_t)(checksum + tx[i]);
    }

    /* 校验和高字节先发、低字节后发；整帧长度 = 6 字节帧头 + 长度字段2 + package_length。 */
    total_length = (uint16_t)(12U + parameter_count);
    tx[10U + parameter_count] = (uint8_t)((checksum >> 8) & 0xFFU);
    tx[11U + parameter_count] = (uint8_t)(checksum & 0xFFU);

    /* 丢弃上一次命令遗留的接收字节，避免把旧应答误当本次响应。 */
    SysUart_Flush(&SysUart2);
    SysUart_SendBuffer(&SysUart2, tx, total_length);

    /* 在开始计时前初始化输出；0xFF 是“尚无确认码”的哨兵，与模块真实确认码区分。 */
    *response_length = 0;
    *confirmation = 0xFFU;
    package_length = 0;
    total_length = 0;
    start = SysTick_GetMs();

    /* 无符号差值计时可跨越 32 位毫秒回绕；不断排空 RX 队列，逐字节消费直到收齐或超时。 */
    while ((uint32_t)(SysTick_GetMs() - start) < timeout_ms)
    {
        while (SysUart_ReadByte(&SysUart2, &byte) != 0U)
        {
            /* 同步帧头：先找 0xEF，再找紧随其后的 0x01；其余前导噪声全部丢弃。 */
            if (rx_count == 0U)
            {
                if (byte == AS608_HEADER_0)
                {
                    rx[0] = byte;
                    rx_count = 1U;
                }
                continue;
            }

            /* 已收 EF：收到 01 进入收帧；又见 EF 则把它当作新的候选帧头；其他字节复位。 */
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

            /* 帧体入缓冲；任何时刻长度达到容量仍未正常收完，判为超长/畸形帧。 */
            if (rx_count >= AS608_BUFFER_SIZE)
            {
                return 0;
            }

            rx[rx_count] = byte;
            rx_count++;

            /* 收满 9 字节后长度字段就绪：换算出整帧总长，并拒绝无法容纳确认码+校验和
             * 或超过缓冲容量的长度。合法范围 package_length 3~55，对应整帧 12~64 字节。 */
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

            /* 恰好收齐 total_length 字节：复核帧头与应答类型，再验证校验和。 */
            if ((rx_count >= 9U) && (rx_count == total_length))
            {
                if ((rx[0] != AS608_HEADER_0) || (rx[1] != AS608_HEADER_1) ||
                    (rx[6] != AS608_TYPE_RESPONSE))
                {
                    return 0;
                }

                /* 重算 0x07 起始到确认码/数据末尾的累加和，与帧尾两字节（大端）比较。 */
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

                /* rx[9] 为模块确认码；响应数据长度 = package_length - 确认码1 - 校验和2。
                 * 若超过调用方容量只拷贝可容纳的前 data_length 字节，并如实返回拷贝数。 */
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

/*
 * 用默认口令 0x00000000（4 字节全 0）验证模块。参数为口令字，返回确认码 0 即握手成功。
 * 超时 300 ms；这是 Init 的探测手段，不修改模块口令。返回 1 通过，0 超时/拒绝。
 */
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

/* 给模块上电留出 100 ms 启动时间，再握手并把结果缓存供后续操作判断。 */
uint8_t BspAs608_Init(void)
{
    SysTick_DelayMs(100U);
    s_available = BspAs608_VerifyPassword();
    return s_available;
}

/* 查询缓存的在线状态，不发起串口通信；未握手成功时返回 0。 */
uint8_t BspAs608_IsAvailable(void)
{
    return s_available;
}

/* 指令 0x01：命令模块采集指纹图像；有手指且成像合格时确认码为 0。等待上限 300 ms。 */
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

/* 指令 0x02：从当前图像提取特征并写入 buffer 指定的特征缓冲区（1=Buf1，2=Buf2）。
 * 命令只带 1 字节缓冲区号；生成需要时间，等待上限 1000 ms。 */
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

/*
 * 指令 0x04：使用特征缓冲区 1 在模板库中做 1:N 搜索。
 * 参数 5 字节：[缓冲区号=1][起始页高][起始页低=0][数量高=1][数量低=0x2C]，即从 0 起搜 300 枚。
 * 成功应答带 4 字节大端数据：模板槽号 page(2) + 匹配分数 score(2)；失败不写输出参数。
 */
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

    /* 搜索数量 0x012C = 300 枚，起始模板页 0，只搜缓冲区 1。 */
    parameters[0] = 1U;
    parameters[1] = 0x00U;
    parameters[2] = 0x00U;
    parameters[3] = 0x01U;
    parameters[4] = 0x2CU;

    response_length = sizeof(response);
    /* 只有收到至少 4 字节有效负载才解析；大端拼接为 16 位槽号与分数。
     * 未命中（如确认码 0x09）、超时或数据不足时直接返回 0，调用方的 *page、*score 保持原值。 */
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

/* 指令 0x05：合并特征缓冲区 1、2 的特征生成模板，不写入模块模板库。等待上限 1000 ms。 */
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

/* 指令 0x06：把已合并的模板写入模块内部模板库槽号 page。参数 [缓冲区号=1][页号高][页号低]。 */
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

    /* 存储源为特征缓冲区 1；16 位页号按大端拆成高低字节。 */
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

/* 指令 0x0C：删除模板。参数 [起始页高][起始页低][数量高][数量低]，均为大端；
 * 本驱动上层只删单个槽（count=1），失败时不修改 MCU 白名单。等待上限 1000 ms。 */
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

    /* 起始槽号与删除数量各 2 字节，均为高字节在前。 */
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

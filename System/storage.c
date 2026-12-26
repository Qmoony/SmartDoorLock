/*
 * storage.c - 内部 Flash 配置页的读取、校验与整页覆盖写
 * 存储位置为 STM32F103C8 的 64 KB 主 Flash 最后一页（1 KB 页，起始 0x0800FC00）。
 * 写入不是日志式追加：每次保存都先擦除整页，再写入完整的 s_config，期间掉电会丢失旧配置。
 * s_config 是唯一的 RAM 镜像；Storage_Init 之后由应用通过 Storage_Get 原地修改。
 */
#include "stm32f10x.h"
#include "stm32f10x_flash.h"
#include "storage.h"
#include "crc.h"
#include <stddef.h>
#include <string.h>

#define STORAGE_MAGIC 0x4C4F434BU   /* ASCII "LOCK" 的 32 位值，用作可靠配置的标识。 */
#define STORAGE_VERSION 1U          /* 当前配置结构版本；布局变化时应更新并做迁移或拒绝旧数据。 */
#define STORAGE_FLASH_ADDRESS 0x0800FC00U /* 最后一页起始地址，避开程序代码区。 */

/* RAM 中的配置副本；所有字段修改在此进行，只有 Storage_Save() 才同步到 Flash。 */
static AppConfig_t s_config;

/* 仅对 crc 字段之前的字节计算校验值，回填到镜像末尾。 */
static void Storage_SetCrc(void)
{
    s_config.crc = Crc16_Calc((const uint8_t *)&s_config,
                              (uint16_t)offsetof(AppConfig_t, crc));
}

/*
 * 构造首次上电/配置损坏时使用的默认值：
 * 管理员 123456、普通用户 654321、无门卡和指纹、开锁后 5 秒自动回锁。
 * 先整体清零，保证计数、列表空位和 reserved 都有确定值，再填字段并计算 CRC。
 */
static void Storage_LoadDefaults(void)
{
    memset(&s_config, 0, sizeof(s_config));

    s_config.magic = STORAGE_MAGIC;
    s_config.version = STORAGE_VERSION;
    s_config.size = (uint16_t)sizeof(AppConfig_t);

    memcpy(s_config.admin_password, "123456", 6U);
    memcpy(s_config.user_password, "654321", 6U);

    s_config.card_count = 0;
    s_config.fingerprint_count = 0;
    s_config.auto_lock_seconds = 5U;
    Storage_SetCrc();
}

/*
 * 校验 Flash 中读出的配置是否自洽。头部/版本/大小防止读错布局或未初始化内容；
 * 数量与自动锁范围防止后续数组访问越界或出现除零/异常计时；最后核对整块 CRC。
 * 任一项不满足即视为无效，由调用方整体恢复默认，而不是只修补某个字段。
 */
static uint8_t Storage_IsValid(const AppConfig_t *config)
{
    uint16_t crc;

    if (config->magic != STORAGE_MAGIC)
    {
        return 0;
    }
    if (config->version != STORAGE_VERSION)
    {
        return 0;
    }
    if (config->size != (uint16_t)sizeof(AppConfig_t))
    {
        return 0;
    }
    if (config->card_count > STORAGE_MAX_CARDS)
    {
        return 0;
    }
    if (config->fingerprint_count > STORAGE_MAX_FINGERPRINTS)
    {
        return 0;
    }
    if ((config->auto_lock_seconds == 0U) || (config->auto_lock_seconds > 60U))
    {
        return 0;
    }

    crc = Crc16_Calc((const uint8_t *)config,
                     (uint16_t)offsetof(AppConfig_t, crc));
    if (crc != config->crc)
    {
        return 0;
    }

    return 1;
}

/*
 * 保存当前 RAM 配置并返回是否成功（1 成功，0 失败）。
 * 在关中断区间内完成解锁/擦除/编程/回读/上锁，防止中断访问 Flash 或破坏时序；
 * 记录调用前的 PRIMASK，结束后仅当原先未关中断才重新开中断，保持调用上下文语义。
 */
uint8_t Storage_Save(void)
{
    uint16_t i;
    uint8_t result = 1U;
    uint32_t primask;
    uint16_t halfword;

    Storage_SetCrc(); /* 先让 RAM 镜像内的校验和与即将写入的数据一致。 */

    primask = __get_PRIMASK();
    __disable_irq(); /* 临界区开始：直到 FLASH_Lock() 后恢复中断。 */

    /* Flash 编程前必须解锁，并清除之前可能遗留的结束/编程错误/写保护标志。 */
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);

    /* NOR Flash 只能把 1 写成 0；整页擦除回 0xFF 后才能写入新镜像。擦除失败不再编程。 */
    if (FLASH_ErasePage(STORAGE_FLASH_ADDRESS) != FLASH_COMPLETE)
    {
        result = 0U;
    }
    else
    {
        /* F1 的 Flash 一次编程一个 16 位半字。按字节数组取低地址字节作低 8 位，
         * 高地址字节左移 8 位作高 8 位，使 Flash 中的字节序列与 RAM 镜像逐字节一致。 */
        for (i = 0; i < (uint16_t)sizeof(AppConfig_t); i += 2U)
        {
            halfword = (uint16_t)((uint16_t)((const uint8_t *)&s_config)[i] |
                                  ((uint16_t)((const uint8_t *)&s_config)[i + 1U] << 8));

            if (FLASH_ProgramHalfWord(STORAGE_FLASH_ADDRESS + i, halfword) != FLASH_COMPLETE)
            {
                result = 0U; /* 编程超时/失败：保留失败结果，立即停止后续半字写入。 */
                break;
            }

            /* 每次编程后立刻从 Flash 地址回读并与写入值比较；volatile 保证真实读取。 */
            if (*(volatile uint16_t *)(STORAGE_FLASH_ADDRESS + i) != halfword)
            {
                result = 0U;
                break;
            }
        }
    }

    FLASH_Lock(); /* 无论擦除/编程结果如何都重新上锁，防止误写。 */

    if (primask == 0U)
    {
        __enable_irq(); /* 仅恢复原来处于开启状态的中断；原本关着就保持关闭。 */
    }

    return result;
}

/*
 * 上电初始化：先把整个配置镜像从 Flash 线性拷贝到 RAM，再执行完整校验。
 * 若 Flash 为空、记录损坏或布局不匹配，回退到默认密码/空名单并尝试立即覆盖保存，
 * 使下一次复位可直接读到有效记录。忽略保存返回值：即使写回失败，RAM 仍可运行。
 */
void Storage_Init(void)
{
    memcpy(&s_config, (const void *)STORAGE_FLASH_ADDRESS, sizeof(s_config));

    if (Storage_IsValid(&s_config) == 0U)
    {
        Storage_LoadDefaults();
        (void)Storage_Save();
    }
}

/* 返回静态 RAM 镜像地址，不分配、不拷贝；调用方对返回指针的修改在下次保存前仅存在于 RAM。 */
AppConfig_t *Storage_Get(void)
{
    return &s_config;
}

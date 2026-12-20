#include "stm32f10x.h"
#include "stm32f10x_flash.h"
#include "storage.h"
#include "crc.h"
#include <stddef.h>
#include <string.h>

#define STORAGE_MAGIC 0x4C4F434BU
#define STORAGE_VERSION 1U
#define STORAGE_FLASH_ADDRESS 0x0800FC00U

static AppConfig_t s_config;

static void Storage_SetCrc(void)
{
    s_config.crc = Crc16_Calc((const uint8_t *)&s_config,
                              (uint16_t)offsetof(AppConfig_t, crc));
}

static void Storage_LoadDefaults(void)
{
    memset(&s_config, 0, sizeof(s_config));

    s_config.magic = STORAGE_MAGIC;
    s_config.version = STORAGE_VERSION;
    s_config.size = (uint16_t)sizeof(AppConfig_t);

    s_config.admin_password[0] = '1';
    s_config.admin_password[1] = '2';
    s_config.admin_password[2] = '3';
    s_config.admin_password[3] = '4';
    s_config.admin_password[4] = '5';
    s_config.admin_password[5] = '6';

    s_config.user_password[0] = '6';
    s_config.user_password[1] = '5';
    s_config.user_password[2] = '4';
    s_config.user_password[3] = '3';
    s_config.user_password[4] = '2';
    s_config.user_password[5] = '1';

    s_config.card_count = 0;
    s_config.fingerprint_count = 0;
    s_config.auto_lock_seconds = 5U;
    Storage_SetCrc();
}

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

uint8_t Storage_Save(void)
{
    uint16_t i;
    uint8_t result = 1U;
    uint32_t primask;
    uint16_t halfword;

    Storage_SetCrc();

    primask = __get_PRIMASK();
    __disable_irq();

    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);

    if (FLASH_ErasePage(STORAGE_FLASH_ADDRESS) != FLASH_COMPLETE)
    {
        result = 0U;
    }
    else
    {
        for (i = 0; i < (uint16_t)sizeof(AppConfig_t); i += 2U)
        {
            halfword = (uint16_t)((uint16_t)((const uint8_t *)&s_config)[i] |
                                  ((uint16_t)((const uint8_t *)&s_config)[i + 1U] << 8));

            if (FLASH_ProgramHalfWord(STORAGE_FLASH_ADDRESS + i, halfword) != FLASH_COMPLETE)
            {
                result = 0U;
                break;
            }

            if (*(volatile uint16_t *)(STORAGE_FLASH_ADDRESS + i) != halfword)
            {
                result = 0U;
                break;
            }
        }
    }

    FLASH_Lock();

    if (primask == 0U)
    {
        __enable_irq();
    }

    return result;
}

void Storage_Init(void)
{
    memcpy(&s_config, (const void *)STORAGE_FLASH_ADDRESS, sizeof(s_config));

    if (Storage_IsValid(&s_config) == 0U)
    {
        Storage_LoadDefaults();
        (void)Storage_Save();
    }
}

AppConfig_t *Storage_Get(void)
{
    return &s_config;
}

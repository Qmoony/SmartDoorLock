/*
 * storage.h - 掉电保存的门锁配置
 * 配置整体存放在 STM32F103 内部 Flash 的最后一页，掉电后保留。
 * RAM 中只有一份 s_config；Storage_Get() 供业务层直接读写，持久化须显式 Storage_Save()。
 */
#ifndef STORAGE_H
#define STORAGE_H

#include <stdint.h>

#define STORAGE_MAX_CARDS 7U        /* 白名单门卡容量，对应本地删除键 1~7。 */
#define STORAGE_MAX_FINGERPRINTS 8U /* 可登记指纹模板数，模板 ID 范围为 0~(上限-1)。 */

/*
 * Flash 中保存的完整配置镜像。编译器可能在字段间插入对齐填充；
 * 写入、读取和校验都按整个对象的字节表示进行，CRC 覆盖 crc 字段之前的全部字节。
 */
typedef struct
{
    uint32_t magic;                           /* 配置标识，用于区分有效记录与从未写入的 Flash。 */
    uint16_t version;                         /* 配置布局版本，当前仅接受同一版本。 */
    uint16_t size;                            /* 应为 sizeof(AppConfig_t)，防止结构布局不一致。 */
    uint8_t admin_password[6];                /* 管理员密码，明文 ASCII；可进入本地/蓝牙管理。 */
    uint8_t user_password[6];                 /* 普通用户密码，明文 ASCII；只用于开锁。 */
    uint8_t card_count;                       /* 有效门卡数量，范围 0~STORAGE_MAX_CARDS。 */
    uint8_t card_uids[STORAGE_MAX_CARDS][4];  /* 门卡 4 字节 UID 白名单；仅前 card_count 项有效。 */
    uint8_t fingerprint_count;                /* 有效指纹 ID 数量，范围 0~STORAGE_MAX_FINGERPRINTS。 */
    uint8_t fingerprint_ids[STORAGE_MAX_FINGERPRINTS]; /* AS608 模板槽号白名单；仅前 fingerprint_count 项有效。 */
    uint8_t auto_lock_seconds;                /* 开锁后自动回锁延时，单位秒，有效范围 1~60。 */
    uint8_t reserved[7];                      /* 保留并清零；仍参与 CRC 计算。 */
    uint16_t crc;                             /* 前面所有字节的 CRC16，位于结构体末尾。 */
} AppConfig_t;

/*
 * 上电加载配置：从 Flash 拷贝到 RAM；标识、版本、大小、计数、范围或 CRC
 * 任一校验失败时恢复默认配置并尝试写回。不保证写回一定成功。
 */
void Storage_Init(void);

/* 返回内部 RAM 配置的可写指针；复位前一直有效，修改后需 Storage_Save() 才写入 Flash。 */
AppConfig_t *Storage_Get(void);

/*
 * 刷新 CRC 并把当前 RAM 配置写入 Flash：擦除配置页、逐半字编程、回读校验。
 * 擦除/编程/校验任一步失败返回 0，全部成功返回 1；保存期间会短暂关中断。
 */
uint8_t Storage_Save(void);

#endif /* STORAGE_H */

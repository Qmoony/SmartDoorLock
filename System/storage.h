#ifndef STORAGE_H
#define STORAGE_H

#include <stdint.h>

#define STORAGE_MAX_CARDS 7U
#define STORAGE_MAX_FINGERPRINTS 8U

typedef struct
{
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint8_t admin_password[6];
    uint8_t user_password[6];
    uint8_t card_count;
    uint8_t card_uids[STORAGE_MAX_CARDS][4];
    uint8_t fingerprint_count;
    uint8_t fingerprint_ids[STORAGE_MAX_FINGERPRINTS];
    uint8_t auto_lock_seconds;
    uint8_t reserved[7];
    uint16_t crc;
} AppConfig_t;

void Storage_Init(void);
AppConfig_t *Storage_Get(void);
uint8_t Storage_Save(void);

#endif /* STORAGE_H */

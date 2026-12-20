#include "stm32f10x.h"
#include "app.h"
#include "sys_tick.h"
#include "sys_uart.h"
#include "bsp_keypad.h"
#include "bsp_relay.h"
#include "bsp_oled.h"
#include "bsp_rfid.h"
#include "bsp_hc06.h"
#include "bsp_as608.h"
#include "storage.h"
#include "password.h"
#include <string.h>

#define APP_PASSWORD_LENGTH PASSWORD_LENGTH
#define APP_MAX_INPUT_LENGTH 16U
#define APP_KEY_PERIOD_MS 10U
#define APP_CARD_PERIOD_MS 100U
#define APP_FP_PERIOD_MS 150U
#define APP_INPUT_TIMEOUT_MS 30000U
#define APP_SCREEN_TIMEOUT_MS 30000U
#define APP_CARD_MISS_LIMIT 5U
#define APP_FAIL_LIMIT 5U
#define APP_LOCKOUT_MS 60000U
#define APP_BT_ADMIN_TIMEOUT_MS 30000U
#define APP_BT_FP_NONE 0U
#define APP_BT_FP_FIRST 1U
#define APP_BT_FP_SECOND 2U
#define APP_BT_FP_RELEASE 3U
#define APP_DEBUG_UART 0U

typedef enum
{
    APP_STATE_LOCKED = 0,
    APP_STATE_PASSWORD,
    APP_STATE_ADMIN_AUTH,
    APP_STATE_UNLOCKED,
    APP_STATE_MENU,
    APP_STATE_ADMIN_NEW,
    APP_STATE_ADMIN_CONFIRM,
    APP_STATE_USER_NEW,
    APP_STATE_USER_CONFIRM,
    APP_STATE_CARD_ADD,
    APP_STATE_CARD_DELETE,
    APP_STATE_FP_MENU,
    APP_STATE_FP_ENROLL_FIRST,
    APP_STATE_FP_ENROLL_SECOND,
    APP_STATE_FP_DELETE,
    APP_STATE_LOCKOUT
} AppState_t;

#define APP_UNLOCK_PASSWORD 0U
#define APP_UNLOCK_CARD 1U
#define APP_UNLOCK_BLUETOOTH 2U
#define APP_UNLOCK_FINGERPRINT 3U

static AppConfig_t *s_config = 0;
static AppState_t s_state = APP_STATE_LOCKED;
static uint8_t s_input[APP_MAX_INPUT_LENGTH + 1U];
static uint8_t s_input_len = 0;
static uint8_t s_temp_password[APP_PASSWORD_LENGTH];
static uint8_t s_fail_count = 0;
static uint8_t s_unlock_source = APP_UNLOCK_PASSWORD;
static uint8_t s_card_present = 1;
static uint8_t s_card_ignore = 1;
static uint8_t s_card_misses = 0;
static uint8_t s_countdown_last = 0xFFU;
static uint8_t s_screen_on = 1U;
static uint8_t s_display_dirty = 1;
static uint32_t s_last_key_ms = 0;
static uint32_t s_last_card_ms = 0;
static uint32_t s_last_fp_ms = 0;
static uint32_t s_last_activity_ms = 0;
static uint32_t s_unlock_ms = 0;
static uint32_t s_lockout_until = 0;
static char s_notice[22];
static uint32_t s_notice_until = 0;
static char s_bt_line[40];
static uint8_t s_bt_line_len = 0;
static uint8_t s_bt_discard = 0;
static uint8_t s_bt_admin_active = 0U;
static uint32_t s_bt_admin_until = 0;
static uint8_t s_fp_new_id = 0;
static uint8_t s_bt_fp_state = APP_BT_FP_NONE;
static uint8_t s_bt_fp_id = 0U;

static const char s_hex[] = "0123456789ABCDEF";

static void App_SetNotice(const char *text, uint32_t duration_ms);
static void App_WakeScreen(void);
static void App_SleepScreen(void);
static void App_ResetInput(void);
static void App_InputAdd(uint8_t digit);
static uint8_t App_IsDigit(uint8_t key);
static void App_AuthFailure(const char *message, uint32_t now);
static void App_Unlock(uint8_t source);
static void App_Lock(void);
static void App_StartAddCard(void);
static void App_AddCard(const uint8_t uid[4]);
static void App_DeleteCard(uint8_t index);
static uint8_t App_IsKnownCard(const uint8_t uid[4]);
static void App_HandleCard(const uint8_t uid[4]);
static void App_HandleKey(uint8_t key, uint32_t now);
static void App_PollCard(uint32_t now);
static void App_PollFingerprint(uint32_t now);
static uint8_t App_IsKnownFingerprint(uint16_t id);
static uint8_t App_AllocateFingerprintId(uint8_t *id);
static void App_AddFingerprintId(uint16_t id);
static void App_DeleteFingerprintId(uint16_t id);
static void App_StartFpEnroll(void);
static void App_BtFpClear(void);
static void App_BtFpStart(void);
static void App_BtFpCapture(void);
static void App_BtFpCancel(void);
static void App_BtPoll(void);
static void App_BtProcessLine(const char *line);
static void App_Render(void);
static void App_MakeMask(char *text);
static void App_UidToText(char *text, const uint8_t uid[4]);
static void App_UintToText(uint32_t value, char *text);

static void App_WakeScreen(void)
{
    s_last_activity_ms = SysTick_GetMs();

    if (s_screen_on == 0U)
    {
        s_screen_on = 1U;
        BspOled_DisplayOn();
        s_display_dirty = 1U;
    }
}

static void App_SleepScreen(void)
{
    if (s_screen_on != 0U)
    {
        s_screen_on = 0U;
        BspOled_DisplayOff();
        s_display_dirty = 0U;
    }
}

static void App_BtFpClear(void)
{
    s_bt_fp_state = APP_BT_FP_NONE;
    s_bt_fp_id = 0U;
}

static void App_BtAdminInvalidate(void)
{
    s_bt_admin_active = 0U;
    s_bt_admin_until = 0U;
    App_BtFpClear();
}

static void App_BtAdminTouch(uint32_t now)
{
    s_bt_admin_active = 1U;
    s_bt_admin_until = now + APP_BT_ADMIN_TIMEOUT_MS;
}

static uint8_t App_BtAdminIsValid(uint32_t now)
{
    if (s_bt_admin_active == 0U)
    {
        return 0U;
    }

    if ((s_state != APP_STATE_LOCKED) ||
        ((int32_t)(now - s_bt_admin_until) >= 0))
    {
        App_BtAdminInvalidate();
        return 0U;
    }

    return 1U;
}

static void App_SetNotice(const char *text, uint32_t duration_ms)
{
    uint8_t i;

    App_WakeScreen();

    for (i = 0; (i < (uint8_t)(sizeof(s_notice) - 1U)) && (text[i] != '\0'); i++)
    {
        s_notice[i] = text[i];
    }
    s_notice[i] = '\0';
    s_notice_until = SysTick_GetMs() + duration_ms;
    s_display_dirty = 1;
}

static void App_ResetInput(void)
{
    s_input_len = 0;
    s_input[0] = '\0';
}

static uint8_t App_IsDigit(uint8_t key)
{
    if ((key >= (uint8_t)'0') && (key <= (uint8_t)'9'))
    {
        return 1;
    }

    return 0;
}

static void App_InputAdd(uint8_t digit)
{
    if (s_input_len < APP_MAX_INPUT_LENGTH)
    {
        s_input[s_input_len] = digit;
        s_input_len++;
        s_input[s_input_len] = '\0';
    }
}

static void App_AuthFailure(const char *message, uint32_t now)
{
    s_fail_count++;
    App_ResetInput();

#if APP_DEBUG_UART
    SysUart_SendString(&SysUart1, "PWD FAIL: ");
    SysUart_SendString(&SysUart1, message);
    SysUart_SendString(&SysUart1, "\r\n");
#endif

    if (s_fail_count >= APP_FAIL_LIMIT)
    {
        s_state = APP_STATE_LOCKOUT;
        s_lockout_until = now + APP_LOCKOUT_MS;
        s_countdown_last = 0xFFU;
        s_display_dirty = 1;
        App_BtAdminInvalidate();
    }
    else
    {
        s_state = APP_STATE_LOCKED;
        App_SetNotice(message, 1500U);
    }
}

static void App_Unlock(uint8_t source)
{
    App_BtAdminInvalidate();
    App_WakeScreen();
    BspRelay_Set(1);
    s_state = APP_STATE_UNLOCKED;
    s_unlock_ms = SysTick_GetMs();
    s_unlock_source = source;
    s_fail_count = 0;
    s_countdown_last = 0xFFU;
    s_last_activity_ms = s_unlock_ms;
    s_notice[0] = '\0';
    s_notice_until = 0;
    App_ResetInput();
    s_display_dirty = 1;

    if (source == APP_UNLOCK_CARD)
    {
        SysUart_SendString(&SysUart1, "UNLOCK BY CARD\r\n");
    }
    else if (source == APP_UNLOCK_BLUETOOTH)
    {
        SysUart_SendString(&SysUart1, "UNLOCK BY BLUETOOTH\r\n");
    }
    else if (source == APP_UNLOCK_FINGERPRINT)
    {
        SysUart_SendString(&SysUart1, "UNLOCK BY FINGERPRINT\r\n");
    }
    else
    {
        SysUart_SendString(&SysUart1, "UNLOCK BY PASSWORD\r\n");
    }
}

static void App_Lock(void)
{
    BspRelay_Set(0);
    s_state = APP_STATE_LOCKED;
    s_unlock_source = APP_UNLOCK_PASSWORD;
    s_last_activity_ms = SysTick_GetMs();
    s_countdown_last = 0xFFU;
    App_ResetInput();
    s_display_dirty = 1;
}

static void App_StartAddCard(void)
{
    s_state = APP_STATE_CARD_ADD;
    s_card_ignore = s_card_present;
    s_last_activity_ms = SysTick_GetMs();
    s_notice[0] = '\0';
    s_notice_until = 0;
    s_display_dirty = 1;
}

static void App_AddCard(const uint8_t uid[4])
{
    uint8_t i;
    uint32_t now;

    if (s_config->card_count >= STORAGE_MAX_CARDS)
    {
        s_state = APP_STATE_MENU;
        App_SetNotice("CARD FULL", 1500U);
        return;
    }

    for (i = 0; i < s_config->card_count; i++)
    {
        if (memcmp(s_config->card_uids[i], uid, 4U) == 0)
        {
            s_state = APP_STATE_MENU;
            App_SetNotice("CARD EXISTS", 1500U);
            return;
        }
    }

    memcpy(s_config->card_uids[s_config->card_count], uid, 4U);
    s_config->card_count++;
    now = SysTick_GetMs();
    s_state = APP_STATE_MENU;
    s_last_activity_ms = now;
    s_display_dirty = 1;

    if (Storage_Save() != 0U)
    {
        App_SetNotice("CARD ADDED", 1500U);
    }
    else
    {
        App_SetNotice("SAVE FAIL", 1500U);
    }
}

static uint8_t App_RemoveCardAt(uint8_t index)
{
    uint8_t i;

    if (index >= s_config->card_count)
    {
        return 0U;
    }

    for (i = index; i < (uint8_t)(s_config->card_count - 1U); i++)
    {
        memcpy(s_config->card_uids[i], s_config->card_uids[i + 1U], 4U);
    }

    memset(s_config->card_uids[s_config->card_count - 1U], 0, 4U);
    s_config->card_count--;

    return Storage_Save();
}

static void App_DeleteCard(uint8_t index)
{
    uint32_t now;

    if (index >= s_config->card_count)
    {
        return;
    }

    now = SysTick_GetMs();
    s_state = APP_STATE_MENU;
    s_last_activity_ms = now;
    s_display_dirty = 1;

    if (App_RemoveCardAt(index) != 0U)
    {
        App_SetNotice("CARD DELETED", 1500U);
    }
    else
    {
        App_SetNotice("SAVE FAIL", 1500U);
    }
}

static uint8_t App_IsKnownCard(const uint8_t uid[4])
{
    uint8_t i;

    for (i = 0; i < s_config->card_count; i++)
    {
        if (memcmp(s_config->card_uids[i], uid, 4U) == 0)
        {
            return 1;
        }
    }

    return 0;
}

static void App_HandleCard(const uint8_t uid[4])
{
    if (s_state == APP_STATE_LOCKED)
    {
        if (s_card_ignore != 0U)
        {
            return;
        }

        if (App_IsKnownCard(uid) != 0U)
        {
            App_Unlock(APP_UNLOCK_CARD);
        }
        else
        {
            App_SetNotice("UNKNOWN CARD", 1500U);
        }
    }
    else if (s_state == APP_STATE_CARD_ADD)
    {
        if (s_card_ignore == 0U)
        {
            App_AddCard(uid);
        }
    }
}

static void App_HandleKey(uint8_t key, uint32_t now)
{
    uint8_t index;

    App_WakeScreen();
    s_last_activity_ms = now;

    switch (s_state)
    {
        case APP_STATE_LOCKED:
            if (App_IsDigit(key) != 0U)
            {
                App_ResetInput();
                s_state = APP_STATE_PASSWORD;
                App_InputAdd(key);
                s_display_dirty = 1;
            }
            else if (key == 'A')
            {
                App_ResetInput();
                s_state = APP_STATE_ADMIN_AUTH;
                s_display_dirty = 1;
            }
            break;

        case APP_STATE_PASSWORD:
            if (App_IsDigit(key) != 0U)
            {
                App_InputAdd(key);
                s_display_dirty = 1;
            }
            else if (key == '*')
            {
                App_ResetInput();
                s_display_dirty = 1;
            }
            else if (key == '#')
            {
                if (Password_MatchesAny(s_input, s_input_len,
                                        s_config->admin_password,
                                        s_config->user_password) != 0U)
                {
                    App_Unlock(APP_UNLOCK_PASSWORD);
                }
                else
                {
                    App_AuthFailure("WRONG PASSWORD", now);
                }
            }
            else if (key == 'B')
            {
                s_state = APP_STATE_LOCKED;
                App_ResetInput();
                s_display_dirty = 1;
            }
            break;

        case APP_STATE_ADMIN_AUTH:
            if (App_IsDigit(key) != 0U)
            {
                if (s_input_len < APP_PASSWORD_LENGTH)
                {
                    App_InputAdd(key);
                    s_display_dirty = 1;
                }
            }
            else if (key == '*')
            {
                App_ResetInput();
                s_display_dirty = 1;
            }
            else if (key == '#')
            {
                if (Password_MatchExact(s_input, s_input_len,
                                        s_config->admin_password) != 0U)
                {
                    s_state = APP_STATE_MENU;
                    s_fail_count = 0;
                    App_ResetInput();
                    s_display_dirty = 1;
                }
                else
                {
                    App_AuthFailure("WRONG ADMIN PWD", now);
                }
            }
            else if (key == 'B')
            {
                s_state = APP_STATE_LOCKED;
                App_ResetInput();
                s_display_dirty = 1;
            }
            break;

        case APP_STATE_UNLOCKED:
            if (key == '#')
            {
                App_Lock();
                App_SetNotice("LOCKED", 1000U);
            }
            break;

        case APP_STATE_MENU:
            if (key == '1')
            {
                App_ResetInput();
                s_state = APP_STATE_ADMIN_NEW;
                s_display_dirty = 1;
            }
            else if (key == '2')
            {
                App_ResetInput();
                s_state = APP_STATE_USER_NEW;
                s_display_dirty = 1;
            }
            else if (key == '3')
            {
                App_StartAddCard();
            }
            else if (key == '4')
            {
                App_ResetInput();
                s_state = APP_STATE_CARD_DELETE;
                s_display_dirty = 1;
            }
            else if (key == '5')
            {
                if (BspAs608_IsAvailable() == 0U)
                {
                    (void)BspAs608_Init();
                }

                if (BspAs608_IsAvailable() != 0U)
                {
                    s_state = APP_STATE_FP_MENU;
                    s_display_dirty = 1;
                }
                else
                {
                    App_SetNotice("FP NOT FOUND", 1500U);
                }
                App_ResetInput();
            }
            else if ((key == '6') || (key == 'B'))
            {
                s_state = APP_STATE_LOCKED;
                App_ResetInput();
                s_display_dirty = 1;
            }
            break;

        case APP_STATE_ADMIN_NEW:
        case APP_STATE_USER_NEW:
            if (App_IsDigit(key) != 0U)
            {
                if (s_input_len < APP_PASSWORD_LENGTH)
                {
                    App_InputAdd(key);
                    s_display_dirty = 1;
                }
            }
            else if (key == '*')
            {
                App_ResetInput();
                s_display_dirty = 1;
            }
            else if (key == '#')
            {
                if (s_input_len == APP_PASSWORD_LENGTH)
                {
                    memcpy(s_temp_password, s_input, APP_PASSWORD_LENGTH);
                    if (s_state == APP_STATE_ADMIN_NEW)
                    {
                        s_state = APP_STATE_ADMIN_CONFIRM;
                    }
                    else
                    {
                        s_state = APP_STATE_USER_CONFIRM;
                    }
                    App_ResetInput();
                    s_display_dirty = 1;
                }
                else
                {
                    App_SetNotice("NEED 6 DIGITS", 1500U);
                }
            }
            else if (key == 'B')
            {
                s_state = APP_STATE_MENU;
                App_ResetInput();
                s_display_dirty = 1;
            }
            break;

        case APP_STATE_ADMIN_CONFIRM:
        case APP_STATE_USER_CONFIRM:
            if (App_IsDigit(key) != 0U)
            {
                if (s_input_len < APP_PASSWORD_LENGTH)
                {
                    App_InputAdd(key);
                    s_display_dirty = 1;
                }
            }
            else if (key == '*')
            {
                App_ResetInput();
                s_display_dirty = 1;
            }
            else if (key == '#')
            {
                if ((s_input_len == APP_PASSWORD_LENGTH) &&
                    (memcmp(s_input, s_temp_password, APP_PASSWORD_LENGTH) == 0))
                {
                    if (s_state == APP_STATE_ADMIN_CONFIRM)
                    {
                        memcpy(s_config->admin_password, s_temp_password, APP_PASSWORD_LENGTH);
                    }
                    else
                    {
                        memcpy(s_config->user_password, s_temp_password, APP_PASSWORD_LENGTH);
                    }

                    if (Storage_Save() != 0U)
                    {
                        App_SetNotice("PASSWORD SAVED", 1500U);
                    }
                    else
                    {
                        App_SetNotice("SAVE FAIL", 1500U);
                    }

                    s_state = APP_STATE_MENU;
                    App_ResetInput();
                    s_display_dirty = 1;
                }
                else
                {
                    App_SetNotice("PASSWORDS DIFFER", 1500U);
                    if (s_state == APP_STATE_ADMIN_CONFIRM)
                    {
                        s_state = APP_STATE_ADMIN_NEW;
                    }
                    else
                    {
                        s_state = APP_STATE_USER_NEW;
                    }
                    App_ResetInput();
                    s_display_dirty = 1;
                }
            }
            else if (key == 'B')
            {
                s_state = APP_STATE_MENU;
                App_ResetInput();
                s_display_dirty = 1;
            }
            break;

        case APP_STATE_CARD_ADD:
            if ((key == 'B') || (key == '*'))
            {
                s_state = APP_STATE_MENU;
                s_display_dirty = 1;
            }
            break;

        case APP_STATE_CARD_DELETE:
            if ((key >= '1') && (key <= '7'))
            {
                index = (uint8_t)(key - '1');
                if (index < s_config->card_count)
                {
                    App_DeleteCard(index);
                }
            }
            else if (key == 'B')
            {
                s_state = APP_STATE_MENU;
                s_display_dirty = 1;
            }
            break;

        case APP_STATE_FP_MENU:
            if (key == '1')
            {
                App_StartFpEnroll();
            }
            else if (key == '2')
            {
                if (BspAs608_IsAvailable() == 0U)
                {
                    App_SetNotice("FP NOT FOUND", 1500U);
                }
                else
                {
                    s_state = APP_STATE_FP_DELETE;
                    s_display_dirty = 1;
                }
            }
            else if ((key == '3') || (key == 'B'))
            {
                s_state = APP_STATE_MENU;
                s_display_dirty = 1;
            }
            break;

        case APP_STATE_FP_ENROLL_FIRST:
        case APP_STATE_FP_ENROLL_SECOND:
            if (key == 'B')
            {
                s_state = APP_STATE_FP_MENU;
                s_display_dirty = 1;
            }
            break;

        case APP_STATE_FP_DELETE:
            if ((key >= '0') && (key <= '7'))
            {
                index = (uint8_t)(key - '0');
                if (App_IsKnownFingerprint((uint16_t)index) != 0U)
                {
                    (void)BspAs608_DeleteModel((uint16_t)index, 1U);
                    App_DeleteFingerprintId((uint16_t)index);
                    s_state = APP_STATE_FP_MENU;
                    if (Storage_Save() != 0U)
                    {
                        App_SetNotice("FP DELETED", 1500U);
                    }
                    else
                    {
                        App_SetNotice("SAVE FAIL", 1500U);
                    }
                }
                else
                {
                    App_SetNotice("NO FP", 1500U);
                }
            }
            else if (key == 'B')
            {
                s_state = APP_STATE_FP_MENU;
                s_display_dirty = 1;
            }
            break;

        case APP_STATE_LOCKOUT:
            break;
    }
}

static void App_PollCard(uint32_t now)
{
    uint8_t uid[4];

    if ((uint32_t)(now - s_last_card_ms) < APP_CARD_PERIOD_MS)
    {
        return;
    }

    s_last_card_ms = now;

    if (BspRfid_ReadUid(uid) != 0U)
    {
        s_card_misses = 0;
        if (s_card_present == 0U)
        {
            s_card_present = 1U;
            App_HandleCard(uid);
        }
    }
    else if (s_card_present != 0U)
    {
        s_card_misses++;
        if (s_card_misses >= APP_CARD_MISS_LIMIT)
        {
            s_card_present = 0U;
            s_card_misses = 0U;
            s_card_ignore = 0U;
            if (s_state == APP_STATE_CARD_ADD)
            {
                s_display_dirty = 1;
            }
        }
    }
}

static uint8_t App_IsKnownFingerprint(uint16_t id)
{
    uint8_t i;

    for (i = 0; i < s_config->fingerprint_count; i++)
    {
        if ((uint16_t)s_config->fingerprint_ids[i] == id)
        {
            return 1;
        }
    }

    return 0;
}

static uint8_t App_AllocateFingerprintId(uint8_t *id)
{
    uint8_t candidate;

    if (id == 0)
    {
        return 0;
    }

    for (candidate = 0; candidate < STORAGE_MAX_FINGERPRINTS; candidate++)
    {
        if (App_IsKnownFingerprint((uint16_t)candidate) == 0U)
        {
            *id = candidate;
            return 1;
        }
    }

    return 0;
}

static void App_AddFingerprintId(uint16_t id)
{
    if ((App_IsKnownFingerprint(id) == 0U) &&
        (s_config->fingerprint_count < STORAGE_MAX_FINGERPRINTS))
    {
        s_config->fingerprint_ids[s_config->fingerprint_count] = (uint8_t)id;
        s_config->fingerprint_count++;
    }
}

static void App_DeleteFingerprintId(uint16_t id)
{
    uint8_t i;
    uint8_t j;

    for (i = 0; i < s_config->fingerprint_count; i++)
    {
        if ((uint16_t)s_config->fingerprint_ids[i] == id)
        {
            for (j = i; j < (uint8_t)(s_config->fingerprint_count - 1U); j++)
            {
                s_config->fingerprint_ids[j] = s_config->fingerprint_ids[j + 1U];
            }
            s_config->fingerprint_count--;
            return;
        }
    }
}

static void App_StartFpEnroll(void)
{
    uint8_t id;

    if (BspAs608_IsAvailable() == 0U)
    {
        s_state = APP_STATE_FP_MENU;
        App_SetNotice("FP NOT FOUND", 1500U);
        return;
    }

    if (s_config->fingerprint_count >= STORAGE_MAX_FINGERPRINTS)
    {
        s_state = APP_STATE_FP_MENU;
        App_SetNotice("FP FULL", 1500U);
        return;
    }

    if (App_AllocateFingerprintId(&id) == 0U)
    {
        s_state = APP_STATE_FP_MENU;
        App_SetNotice("FP FULL", 1500U);
        return;
    }

    s_fp_new_id = id;
    s_state = APP_STATE_FP_ENROLL_FIRST;
    s_last_activity_ms = SysTick_GetMs();
    s_notice[0] = '\0';
    s_notice_until = 0;
    s_display_dirty = 1;
}

static void App_PollFingerprint(uint32_t now)
{
    uint16_t page;
    uint16_t score;

    if (BspAs608_IsAvailable() == 0U)
    {
        if (s_bt_fp_state == APP_BT_FP_RELEASE)
        {
            App_BtFpClear();
        }
        return;
    }

    if (s_bt_fp_state == APP_BT_FP_RELEASE)
    {
        if ((uint32_t)(now - s_last_fp_ms) < APP_FP_PERIOD_MS)
        {
            return;
        }
        s_last_fp_ms = now;
        if (BspAs608_GetImage() == 0U)
        {
            App_BtFpClear();
        }
        return;
    }

    if (s_bt_fp_state != APP_BT_FP_NONE)
    {
        return;
    }

    if ((uint32_t)(now - s_last_fp_ms) < APP_FP_PERIOD_MS)
    {
        return;
    }

    s_last_fp_ms = now;

    if (s_state == APP_STATE_LOCKED)
    {
        if (s_config->fingerprint_count == 0U)
        {
            return;
        }

        if (BspAs608_GetImage() == 0U)
        {
            return;
        }
        App_WakeScreen();
        if (BspAs608_Image2Tz(1U) == 0U)
        {
            return;
        }
        if (BspAs608_Search(&page, &score) == 0U)
        {
            return;
        }

        if (App_IsKnownFingerprint(page) != 0U)
        {
            App_Unlock(APP_UNLOCK_FINGERPRINT);
        }
        else
        {
            App_SetNotice("FP UNKNOWN", 1500U);
        }
    }
    else if (s_state == APP_STATE_FP_ENROLL_FIRST)
    {
        if (BspAs608_GetImage() == 0U)
        {
            return;
        }
        App_WakeScreen();
        if (BspAs608_Image2Tz(1U) == 0U)
        {
            s_state = APP_STATE_FP_MENU;
            App_SetNotice("FP CAPTURE ERR", 1500U);
            return;
        }

        s_state = APP_STATE_FP_ENROLL_SECOND;
        s_last_activity_ms = now;
        s_display_dirty = 1;
    }
    else if (s_state == APP_STATE_FP_ENROLL_SECOND)
    {
        if (BspAs608_GetImage() == 0U)
        {
            return;
        }
        App_WakeScreen();
        if (BspAs608_Image2Tz(2U) == 0U)
        {
            s_state = APP_STATE_FP_MENU;
            App_SetNotice("FP CAPTURE ERR", 1500U);
            return;
        }
        if (BspAs608_RegModel() == 0U)
        {
            s_state = APP_STATE_FP_MENU;
            App_SetNotice("FP MATCH ERR", 1500U);
            return;
        }

        (void)BspAs608_DeleteModel((uint16_t)s_fp_new_id, 1U);
        if (BspAs608_StoreModel((uint16_t)s_fp_new_id) == 0U)
        {
            s_state = APP_STATE_FP_MENU;
            App_SetNotice("FP STORE ERR", 1500U);
            return;
        }

        App_AddFingerprintId((uint16_t)s_fp_new_id);
        s_state = APP_STATE_FP_MENU;
        s_last_activity_ms = now;
        if (Storage_Save() != 0U)
        {
            App_SetNotice("FP SAVED", 1500U);
        }
        else
        {
            App_SetNotice("SAVE FAIL", 1500U);
        }
    }
}

static uint8_t App_BtIsSeparator(char value)
{
    return ((value == ' ') || (value == ',')) ? 1U : 0U;
}

static uint8_t App_BtIsSixDigits(const char *text, uint8_t length)
{
    uint8_t i;

    if ((text == 0) || (length != APP_PASSWORD_LENGTH))
    {
        return 0U;
    }

    for (i = 0; i < length; i++)
    {
        if ((text[i] < '0') || (text[i] > '9'))
        {
            return 0U;
        }
    }

    return 1U;
}

static uint8_t App_BtRequireAdmin(uint32_t now)
{
    if (App_BtAdminIsValid(now) == 0U)
    {
        BspHc06_SendString("ERR: AUTH\r\n");
        return 0U;
    }

    App_BtAdminTouch(now);
    return 1U;
}

static void App_BtPasswordFailure(uint32_t now)
{
    App_AuthFailure("BT PASSWORD ERR", now);

    if (s_state == APP_STATE_LOCKOUT)
    {
        App_BtAdminInvalidate();
        BspHc06_SendString("ERR: LOCKOUT\r\n");
    }
    else
    {
        BspHc06_SendString("ERR: PASSWORD\r\n");
    }
}

static void App_BtSendCardList(void)
{
    uint8_t i;
    char number[11];
    char uid_text[9];

    BspHc06_SendString("CARDS: ");
    App_UintToText((uint32_t)s_config->card_count, number);
    BspHc06_SendString(number);
    BspHc06_SendString("\r\n");

    for (i = 0; i < s_config->card_count; i++)
    {
        App_UidToText(uid_text, s_config->card_uids[i]);
        BspHc06_SendString("CARD ");
        App_UintToText((uint32_t)(i + 1U), number);
        BspHc06_SendString(number);
        BspHc06_SendString(": ");
        BspHc06_SendString(uid_text);
        BspHc06_SendString("\r\n");
    }
}

static void App_BtSendFingerprintList(void)
{
    uint8_t i;
    char number[11];

    BspHc06_SendString("FINGERPRINTS: ");
    App_UintToText((uint32_t)s_config->fingerprint_count, number);
    BspHc06_SendString(number);
    BspHc06_SendString("\r\n");

    for (i = 0; i < s_config->fingerprint_count; i++)
    {
        BspHc06_SendString("FP ");
        App_UintToText((uint32_t)s_config->fingerprint_ids[i], number);
        BspHc06_SendString(number);
        BspHc06_SendString("\r\n");
    }
}

static void App_BtFpStart(void)
{
    uint8_t id;
    char number[11];

    if (s_bt_fp_state != APP_BT_FP_NONE)
    {
        BspHc06_SendString("ERR: BUSY\r\n");
        return;
    }

    if (BspAs608_IsAvailable() == 0U)
    {
        BspHc06_SendString("ERR: FP\r\n");
        return;
    }

    if (s_config->fingerprint_count >= STORAGE_MAX_FINGERPRINTS)
    {
        BspHc06_SendString("ERR: FP FULL\r\n");
        return;
    }

    if (App_AllocateFingerprintId(&id) == 0U)
    {
        BspHc06_SendString("ERR: FP FULL\r\n");
        return;
    }

    s_bt_fp_id = id;
    s_bt_fp_state = APP_BT_FP_FIRST;

    BspHc06_SendString("OK: FP START ");
    App_UintToText((uint32_t)id, number);
    BspHc06_SendString(number);
    BspHc06_SendString("\r\nFP PLACE 1\r\n");
}

static void App_BtFpCapture(void)
{
    char number[11];

    if ((s_bt_fp_state != APP_BT_FP_FIRST) &&
        (s_bt_fp_state != APP_BT_FP_SECOND))
    {
        BspHc06_SendString("ERR: FP\r\n");
        return;
    }

    if (BspAs608_GetImage() == 0U)
    {
        BspHc06_SendString("ERR: FP\r\n");
        return;
    }

    if (s_bt_fp_state == APP_BT_FP_FIRST)
    {
        if (BspAs608_Image2Tz(1U) == 0U)
        {
            BspHc06_SendString("ERR: FP\r\n");
            return;
        }

        s_bt_fp_state = APP_BT_FP_SECOND;
        BspHc06_SendString("OK: FP CAPTURED 1\r\nFP PLACE 2\r\n");
        return;
    }

    if (BspAs608_Image2Tz(2U) == 0U)
    {
        BspHc06_SendString("ERR: FP\r\n");
        return;
    }

    if (BspAs608_RegModel() == 0U)
    {
        s_bt_fp_state = APP_BT_FP_RELEASE;
        s_bt_fp_id = 0U;
        BspHc06_SendString("ERR: FP\r\n");
        return;
    }

    (void)BspAs608_DeleteModel((uint16_t)s_bt_fp_id, 1U);
    if (BspAs608_StoreModel((uint16_t)s_bt_fp_id) == 0U)
    {
        s_bt_fp_state = APP_BT_FP_RELEASE;
        s_bt_fp_id = 0U;
        BspHc06_SendString("ERR: FP\r\n");
        return;
    }

    App_AddFingerprintId((uint16_t)s_bt_fp_id);
    if (Storage_Save() == 0U)
    {
        App_DeleteFingerprintId((uint16_t)s_bt_fp_id);
        (void)BspAs608_DeleteModel((uint16_t)s_bt_fp_id, 1U);
        s_bt_fp_state = APP_BT_FP_RELEASE;
        s_bt_fp_id = 0U;
        BspHc06_SendString("ERR: SAVE\r\n");
        return;
    }

    BspHc06_SendString("OK: FP ADDED ");
    App_UintToText((uint32_t)s_bt_fp_id, number);
    BspHc06_SendString(number);
    BspHc06_SendString("\r\n");

    s_bt_fp_state = APP_BT_FP_RELEASE;
    s_bt_fp_id = 0U;
}

static void App_BtFpCancel(void)
{
    if ((s_bt_fp_state == APP_BT_FP_FIRST) ||
        (s_bt_fp_state == APP_BT_FP_SECOND))
    {
        s_bt_fp_state = APP_BT_FP_RELEASE;
        s_bt_fp_id = 0U;
    }

    BspHc06_SendString("OK: FP CANCEL\r\n");
}

static uint8_t App_BtHandleAdminCommand(const char *line, uint8_t length, uint32_t now)
{
    const char *argument;
    const char *value;
    const char *new_password;
    uint8_t is_admin;
    uint8_t index;
    uint8_t id;

    if ((length >= 7U) && (strncmp(line, "PASSWD", 6U) == 0) &&
        (App_BtIsSeparator(line[6]) != 0U))
    {
        if (App_BtRequireAdmin(now) == 0U)
        {
            return 1U;
        }

        argument = &line[7];

        if ((strncmp(argument, "ADMIN", 5U) == 0) &&
            (App_BtIsSeparator(argument[5]) != 0U))
        {
            is_admin = 1U;
            new_password = &argument[6];
        }
        else if ((strncmp(argument, "USER", 4U) == 0) &&
                 (App_BtIsSeparator(argument[4]) != 0U))
        {
            is_admin = 0U;
            new_password = &argument[5];
        }
        else
        {
            BspHc06_SendString("ERR: FORMAT\r\n");
            return 1U;
        }

        if ((strlen(new_password) != 13U) ||
            (App_BtIsSeparator(new_password[6]) == 0U) ||
            (App_BtIsSixDigits(new_password, APP_PASSWORD_LENGTH) == 0U) ||
            (App_BtIsSixDigits(&new_password[7], APP_PASSWORD_LENGTH) == 0U))
        {
            BspHc06_SendString("ERR: FORMAT\r\n");
            return 1U;
        }

        if (memcmp(new_password, &new_password[7], APP_PASSWORD_LENGTH) != 0)
        {
            BspHc06_SendString("ERR: MISMATCH\r\n");
            return 1U;
        }

        if (is_admin != 0U)
        {
            memcpy(s_config->admin_password, new_password, APP_PASSWORD_LENGTH);
            if (Storage_Save() != 0U)
            {
                BspHc06_SendString("OK: ADMIN PASSWORD\r\n");
            }
            else
            {
                BspHc06_SendString("ERR: SAVE\r\n");
            }
        }
        else
        {
            memcpy(s_config->user_password, new_password, APP_PASSWORD_LENGTH);
            if (Storage_Save() != 0U)
            {
                BspHc06_SendString("OK: USER PASSWORD\r\n");
            }
            else
            {
                BspHc06_SendString("ERR: SAVE\r\n");
            }
        }

        return 1U;
    }

    if ((length >= 5U) && (strncmp(line, "CARD", 4U) == 0) &&
        (App_BtIsSeparator(line[4]) != 0U))
    {
        if (App_BtRequireAdmin(now) == 0U)
        {
            return 1U;
        }

        argument = &line[5];

        if (strcmp(argument, "LIST") == 0)
        {
            App_BtSendCardList();
        }
        else if ((strncmp(argument, "DEL", 3U) == 0) &&
                 (App_BtIsSeparator(argument[3]) != 0U))
        {
            value = &argument[4];

            if ((strlen(value) == 1U) && (value[0] >= '1') && (value[0] <= '7'))
            {
                index = (uint8_t)(value[0] - '1');

                if (index < s_config->card_count)
                {
                    if (App_RemoveCardAt(index) != 0U)
                    {
                        BspHc06_SendString("OK: CARD DELETED\r\n");
                    }
                    else
                    {
                        BspHc06_SendString("ERR: SAVE\r\n");
                    }
                }
                else
                {
                    BspHc06_SendString("ERR: CARD\r\n");
                }
            }
            else
            {
                BspHc06_SendString("ERR: CARD\r\n");
            }
        }
        else
        {
            BspHc06_SendString("ERR: FORMAT\r\n");
        }

        return 1U;
    }

    if ((length >= 3U) && (strncmp(line, "FP", 2U) == 0) &&
        (App_BtIsSeparator(line[2]) != 0U))
    {
        if (App_BtRequireAdmin(now) == 0U)
        {
            return 1U;
        }

        argument = &line[3];

        if (strcmp(argument, "LIST") == 0)
        {
            App_BtSendFingerprintList();
        }
        else if (strcmp(argument, "ADD") == 0)
        {
            App_BtFpStart();
        }
        else if (strcmp(argument, "CAPTURE") == 0)
        {
            App_BtFpCapture();
        }
        else if (strcmp(argument, "CANCEL") == 0)
        {
            App_BtFpCancel();
        }
        else if ((strncmp(argument, "DEL", 3U) == 0) &&
                 (App_BtIsSeparator(argument[3]) != 0U))
        {
            if (s_bt_fp_state != APP_BT_FP_NONE)
            {
                BspHc06_SendString("ERR: BUSY\r\n");
                return 1U;
            }

            value = &argument[4];

            if ((strlen(value) == 1U) && (value[0] >= '0') && (value[0] <= '7'))
            {
                id = (uint8_t)(value[0] - '0');

                if ((App_IsKnownFingerprint((uint16_t)id) == 0U) ||
                    (BspAs608_IsAvailable() == 0U) ||
                    (BspAs608_DeleteModel((uint16_t)id, 1U) == 0U))
                {
                    BspHc06_SendString("ERR: FP\r\n");
                }
                else
                {
                    App_DeleteFingerprintId((uint16_t)id);
                    if (Storage_Save() != 0U)
                    {
                        BspHc06_SendString("OK: FP DELETED\r\n");
                    }
                    else
                    {
                        BspHc06_SendString("ERR: SAVE\r\n");
                    }
                }
            }
            else
            {
                BspHc06_SendString("ERR: FP\r\n");
            }
        }
        else
        {
            BspHc06_SendString("ERR: FORMAT\r\n");
        }

        return 1U;
    }

    return 0U;
}

static void App_BtProcessLine(const char *line)
{
    const char *password;
    uint8_t length;
    uint32_t now;

    length = (uint8_t)strlen(line);
    now = SysTick_GetMs();

    if (strcmp(line, "STATUS") == 0)
    {
        if (s_state == APP_STATE_UNLOCKED)
        {
            BspHc06_SendString("STATE: UNLOCKED\r\n");
        }
        else if (s_state == APP_STATE_LOCKED)
        {
            BspHc06_SendString("STATE: LOCKED\r\n");
        }
        else if (s_state == APP_STATE_LOCKOUT)
        {
            BspHc06_SendString("STATE: LOCKOUT\r\n");
        }
        else
        {
            BspHc06_SendString("STATE: BUSY\r\n");
        }
        return;
    }

    if (strcmp(line, "LOCK") == 0)
    {
        if (s_state == APP_STATE_UNLOCKED)
        {
            App_Lock();
            App_SetNotice("BT LOCK", 1000U);
            BspHc06_SendString("OK: LOCKED\r\n");
        }
        else if (s_state == APP_STATE_LOCKED)
        {
            BspHc06_SendString("STATE: LOCKED\r\n");
        }
        else
        {
            BspHc06_SendString("STATE: BUSY\r\n");
        }
        return;
    }

    if (strcmp(line, "LOGOUT") == 0)
    {
        App_BtAdminInvalidate();
        BspHc06_SendString("OK: LOGOUT\r\n");
        return;
    }

    if ((length > 4U) && (strncmp(line, "AUTH", 4U) == 0) &&
        (App_BtIsSeparator(line[4]) != 0U))
    {
        password = &line[5];

        if (s_state != APP_STATE_LOCKED)
        {
            BspHc06_SendString("ERR: BUSY\r\n");
        }
        else if ((App_BtIsSixDigits(password, (uint8_t)strlen(password)) != 0U) &&
                 (memcmp(password, s_config->admin_password, APP_PASSWORD_LENGTH) == 0))
        {
            s_fail_count = 0;
            App_BtAdminTouch(now);
            BspHc06_SendString("OK: ADMIN\r\n");
        }
        else
        {
            App_BtPasswordFailure(now);
        }
        return;
    }

    if ((length > 4U) && (strncmp(line, "OPEN", 4U) == 0) &&
        (App_BtIsSeparator(line[4]) != 0U))
    {
        password = &line[5];

        if (s_state == APP_STATE_LOCKED)
        {
            if ((App_BtIsSixDigits(password, (uint8_t)strlen(password)) != 0U) &&
                ((memcmp(password, s_config->admin_password, APP_PASSWORD_LENGTH) == 0) ||
                 (memcmp(password, s_config->user_password, APP_PASSWORD_LENGTH) == 0)))
            {
                App_Unlock(APP_UNLOCK_BLUETOOTH);
                BspHc06_SendString("OK: UNLOCKED\r\n");
            }
            else
            {
                App_BtPasswordFailure(now);
            }
        }
        else if (s_state == APP_STATE_UNLOCKED)
        {
            BspHc06_SendString("STATE: UNLOCKED\r\n");
        }
        else
        {
            BspHc06_SendString("STATE: BUSY\r\n");
        }
        return;
    }

    if (App_BtHandleAdminCommand(line, length, now) != 0U)
    {
        return;
    }

    BspHc06_SendString("ERR: COMMAND\r\n");
}

static void App_BtPoll(void)
{
    uint8_t data;
    uint32_t now;

    now = SysTick_GetMs();
    if (s_bt_admin_active != 0U)
    {
        (void)App_BtAdminIsValid(now);
    }

    while (BspHc06_ReadByte(&data) != 0U)
    {
        if ((data >= (uint8_t)'a') && (data <= (uint8_t)'z'))
        {
            data = (uint8_t)(data - 32U);
        }

        if ((data == (uint8_t)'\r') || (data == (uint8_t)'\n'))
        {
            if (s_bt_discard != 0U)
            {
                s_bt_discard = 0U;
                s_bt_line_len = 0U;
            }
            else if (s_bt_line_len != 0U)
            {
                s_bt_line[s_bt_line_len] = '\0';
                App_BtProcessLine(s_bt_line);
                s_bt_line_len = 0U;
            }
        }
        else if (s_bt_discard == 0U)
        {
            if (s_bt_line_len < (uint8_t)(sizeof(s_bt_line) - 1U))
            {
                s_bt_line[s_bt_line_len] = (char)data;
                s_bt_line_len++;
            }
            else
            {
                s_bt_discard = 1U;
                s_bt_line_len = 0U;
            }
        }
    }
}

static void App_MakeMask(char *text)
{
    uint8_t i;

    for (i = 0; i < s_input_len; i++)
    {
        text[i] = '*';
    }
    text[s_input_len] = '\0';
}

static void App_UidToText(char *text, const uint8_t uid[4])
{
    uint8_t i;

    for (i = 0; i < 4U; i++)
    {
        text[i * 2U] = s_hex[(uid[i] >> 4) & 0x0FU];
        text[(i * 2U) + 1U] = s_hex[uid[i] & 0x0FU];
    }
    text[8] = '\0';
}

static void App_UintToText(uint32_t value, char *text)
{
    char temp[11];
    uint8_t count = 0;
    uint8_t i;

    if (value == 0U)
    {
        text[0] = '0';
        text[1] = '\0';
        return;
    }

    while ((value != 0U) && (count < 10U))
    {
        temp[count] = (char)('0' + (value % 10U));
        value /= 10U;
        count++;
    }

    for (i = 0; i < count; i++)
    {
        text[i] = temp[count - 1U - i];
    }
    text[count] = '\0';
}

static void App_Render(void)
{
    char line[24];
    char number[11];
    char mask[APP_MAX_INPUT_LENGTH + 1U];
    uint8_t i;
    uint32_t now;
    uint32_t remaining;
    uint32_t auto_ms;
    uint32_t elapsed;

    if (s_config == 0)
    {
        return;
    }

    now = SysTick_GetMs();
    BspOled_Clear();

    switch (s_state)
    {
        case APP_STATE_LOCKED:
            BspOled_ShowString(0, 0, "SMART LOCK");
            BspOled_ShowString(0, 2, "LOCKED");
            BspOled_ShowString(0, 4, "ENTER CODE");
            BspOled_ShowString(0, 6, "A: MENU");
            break;

        case APP_STATE_PASSWORD:
            BspOled_ShowString(0, 0, "SMART LOCK");
            BspOled_ShowString(0, 2, "PASSWORD");
            App_MakeMask(mask);
            BspOled_ShowString(0, 4, mask);
            BspOled_ShowString(0, 6, "#=OK *=CLR B=BACK");
            break;

        case APP_STATE_ADMIN_AUTH:
            BspOled_ShowString(0, 0, "SMART LOCK");
            BspOled_ShowString(0, 2, "ADMIN PASSWORD");
            App_MakeMask(mask);
            BspOled_ShowString(0, 4, mask);
            BspOled_ShowString(0, 6, "#=OK *=CLR B=BACK");
            break;

        case APP_STATE_UNLOCKED:
            BspOled_ShowString(0, 0, "SMART LOCK");
            BspOled_ShowString(0, 2, "UNLOCKED");
            if (s_unlock_source == APP_UNLOCK_CARD)
            {
                BspOled_ShowString(0, 3, "BY CARD");
            }
            else if (s_unlock_source == APP_UNLOCK_BLUETOOTH)
            {
                BspOled_ShowString(0, 3, "BY BLUETOOTH");
            }
            else if (s_unlock_source == APP_UNLOCK_FINGERPRINT)
            {
                BspOled_ShowString(0, 3, "BY FINGERPRINT");
            }
            else
            {
                BspOled_ShowString(0, 3, "BY PASSWORD");
            }

            auto_ms = (uint32_t)s_config->auto_lock_seconds * 1000U;
            elapsed = now - s_unlock_ms;
            if (elapsed >= auto_ms)
            {
                remaining = 0U;
            }
            else
            {
                remaining = ((auto_ms - elapsed) + 999U) / 1000U;
            }
            App_UintToText(remaining, number);
            strcpy(line, "AUTO LOCK ");
            strcat(line, number);
            strcat(line, "s");
            BspOled_ShowString(0, 5, line);
            BspOled_ShowString(0, 7, "#: LOCK");
            break;

        case APP_STATE_MENU:
            BspOled_ShowString(0, 0, "MENU");
            BspOled_ShowString(0, 1, "1 ADMIN PWD");
            BspOled_ShowString(0, 2, "2 USER PWD");
            BspOled_ShowString(0, 3, "3 ADD CARD");
            BspOled_ShowString(0, 4, "4 DEL CARD");
            BspOled_ShowString(0, 5, "5 FP MENU");
            BspOled_ShowString(0, 6, "6 EXIT");
            break;

        case APP_STATE_ADMIN_NEW:
        case APP_STATE_USER_NEW:
            BspOled_ShowString(0, 0, "SETTINGS");
            if (s_state == APP_STATE_ADMIN_NEW)
            {
                BspOled_ShowString(0, 2, "NEW ADMIN PWD");
            }
            else
            {
                BspOled_ShowString(0, 2, "NEW USER PWD");
            }
            App_MakeMask(mask);
            BspOled_ShowString(0, 4, mask);
            BspOled_ShowString(0, 6, "#=OK B=BACK");
            break;

        case APP_STATE_ADMIN_CONFIRM:
        case APP_STATE_USER_CONFIRM:
            BspOled_ShowString(0, 0, "SETTINGS");
            if (s_state == APP_STATE_ADMIN_CONFIRM)
            {
                BspOled_ShowString(0, 2, "CONFIRM ADMIN");
            }
            else
            {
                BspOled_ShowString(0, 2, "CONFIRM USER");
            }
            App_MakeMask(mask);
            BspOled_ShowString(0, 4, mask);
            BspOled_ShowString(0, 6, "#=OK B=BACK");
            break;

        case APP_STATE_CARD_ADD:
            BspOled_ShowString(0, 0, "ADD CARD");
            if (s_card_ignore != 0U)
            {
                BspOled_ShowString(0, 2, "REMOVE CARD");
            }
            else
            {
                BspOled_ShowString(0, 2, "SWIPE CARD");
            }
            BspOled_ShowString(0, 4, "B: BACK");
            break;

        case APP_STATE_CARD_DELETE:
            BspOled_ShowString(0, 0, "DEL CARD");
            if (s_config->card_count == 0U)
            {
                BspOled_ShowString(0, 2, "NO CARDS");
            }
            else
            {
                for (i = 0; i < s_config->card_count; i++)
                {
                    line[0] = (char)('1' + i);
                    line[1] = ':';
                    line[2] = ' ';
                    App_UidToText(&line[3], s_config->card_uids[i]);
                    BspOled_ShowString(0, (uint8_t)(i + 1U), line);
                }
                BspOled_ShowString(0, 7, "");
            }
            break;

        case APP_STATE_FP_MENU:
            BspOled_ShowString(0, 0, "FP MENU");
            BspOled_ShowString(0, 1, "1 ENROLL");
            BspOled_ShowString(0, 2, "2 DELETE");
            BspOled_ShowString(0, 3, "3 EXIT");
            break;

        case APP_STATE_FP_ENROLL_FIRST:
            BspOled_ShowString(0, 0, "FP ENROLL");
            BspOled_ShowString(0, 2, "PLACE FINGER");
            BspOled_ShowString(0, 4, "B: BACK");
            break;

        case APP_STATE_FP_ENROLL_SECOND:
            BspOled_ShowString(0, 0, "FP ENROLL");
            BspOled_ShowString(0, 2, "PLACE AGAIN");
            BspOled_ShowString(0, 4, "B: BACK");
            break;

        case APP_STATE_FP_DELETE:
            BspOled_ShowString(0, 0, "FP DELETE");
            if (s_config->fingerprint_count == 0U)
            {
                BspOled_ShowString(0, 2, "NO FINGERPRINTS");
            }
            else
            {
                strcpy(line, "USED:");
                for (i = 0; i < s_config->fingerprint_count; i++)
                {
                    App_UintToText((uint32_t)s_config->fingerprint_ids[i], number);
                    strcat(line, " ");
                    strcat(line, number);
                }
                BspOled_ShowString(0, 2, line);
                BspOled_ShowString(0, 4, "ENTER ID");
                BspOled_ShowString(0, 6, "B: BACK");
            }
            break;

        case APP_STATE_LOCKOUT:
            BspOled_ShowString(0, 0, "SMART LOCK");
            BspOled_ShowString(0, 2, "TOO MANY TRIES");
            remaining = ((s_lockout_until - now) + 999U) / 1000U;
            App_UintToText(remaining, number);
            strcpy(line, "WAIT ");
            strcat(line, number);
            strcat(line, "s");
            BspOled_ShowString(0, 4, line);
            break;
    }

    if ((s_state != APP_STATE_LOCKOUT) &&
        (s_state != APP_STATE_CARD_DELETE) &&
        (s_notice[0] != '\0'))
    {
        BspOled_ShowString(0, 7, s_notice);
    }

    BspOled_Refresh();
}

void App_Init(void)
{
    s_config = Storage_Get();
    s_state = APP_STATE_LOCKED;
    s_input_len = 0;
    s_input[0] = '\0';
    s_fail_count = 0;
    s_unlock_source = APP_UNLOCK_PASSWORD;
    s_card_present = 1U;
    s_card_ignore = 1U;
    s_card_misses = 0U;
    s_fp_new_id = 0U;
    s_last_fp_ms = SysTick_GetMs();
    s_last_key_ms = SysTick_GetMs();
    s_last_card_ms = SysTick_GetMs();
    s_last_activity_ms = SysTick_GetMs();
    s_unlock_ms = SysTick_GetMs();
    s_lockout_until = 0;
    s_bt_line_len = 0U;
    s_bt_discard = 0U;
    s_bt_admin_active = 0U;
    s_bt_admin_until = 0U;
    s_bt_fp_state = APP_BT_FP_NONE;
    s_bt_fp_id = 0U;
    s_screen_on = 1U;
    s_display_dirty = 1U;
    s_notice[0] = '\0';
    s_notice_until = 0;
    s_countdown_last = 0xFFU;

    BspRelay_Set(0);
    BspOled_DisplayOn();

    SysUart_SendString(&SysUart1, "\r\nSmartDoorLock firmware ready\r\n");

    BspOled_Clear();
    BspOled_ShowString(0, 0, "SMART LOCK");
    BspOled_ShowString(0, 2, "BASE FIRMWARE");
    BspOled_ShowString(0, 4, "STARTING...");
    BspOled_Refresh();

    SysTick_DelayMs(500U);

    BspRelay_Set(0);
    s_display_dirty = 1;
}

void App_Loop(void)
{
    uint32_t now;
    uint8_t key;
    uint32_t auto_ms;
    uint32_t elapsed;
    uint32_t remaining;

    now = SysTick_GetMs();

    if ((s_notice[0] != '\0') && ((int32_t)(now - s_notice_until) >= 0))
    {
        s_notice[0] = '\0';
        s_notice_until = 0;
        s_display_dirty = 1;
    }

    if ((uint32_t)(now - s_last_key_ms) >= APP_KEY_PERIOD_MS)
    {
        s_last_key_ms = now;
        key = BspKeypad_Scan();
        if (key != 0U)
        {
#if APP_DEBUG_UART
            {
                char key_text[2];
                char state_text[11];

                key_text[0] = (char)key;
                key_text[1] = '\0';
                App_UintToText((uint32_t)s_state, state_text);
                SysUart_SendString(&SysUart1, "KEY=");
                SysUart_SendString(&SysUart1, key_text);
                SysUart_SendString(&SysUart1, " STATE=");
                SysUart_SendString(&SysUart1, state_text);
                SysUart_SendString(&SysUart1, "\r\n");
            }
#endif
            App_HandleKey(key, now);
        }
    }

    App_PollCard(now);
    App_PollFingerprint(now);
    App_BtPoll();

    /* The poll handlers may update s_unlock_ms or s_last_activity_ms with a
       timestamp later than the one captured at the start of this loop.
       Refresh now before any unsigned elapsed-time comparison. */
    now = SysTick_GetMs();

    if (s_state == APP_STATE_UNLOCKED)
    {
        auto_ms = (uint32_t)s_config->auto_lock_seconds * 1000U;
        elapsed = now - s_unlock_ms;

        if (elapsed >= auto_ms)
        {
            App_Lock();
            App_SetNotice("LOCKED", 1000U);
        }
        else
        {
            remaining = ((auto_ms - elapsed) + 999U) / 1000U;
            if (remaining != s_countdown_last)
            {
                s_countdown_last = (uint8_t)remaining;
                s_display_dirty = 1;
            }
        }
    }
    else if (s_state == APP_STATE_LOCKOUT)
    {
        if ((int32_t)(now - s_lockout_until) >= 0)
        {
            s_fail_count = 0;
            s_state = APP_STATE_LOCKED;
            s_display_dirty = 1;
            App_SetNotice("READY", 1500U);
        }
        else
        {
            remaining = ((s_lockout_until - now) + 999U) / 1000U;
            if (remaining != s_countdown_last)
            {
                s_countdown_last = (uint8_t)remaining;
                s_display_dirty = 1;
            }
        }
    }
    else if (s_state != APP_STATE_LOCKED)
    {
        if ((uint32_t)(now - s_last_activity_ms) >= APP_INPUT_TIMEOUT_MS)
        {
            s_state = APP_STATE_LOCKED;
            App_ResetInput();
            s_display_dirty = 1;
            App_SetNotice("TIMEOUT", 1500U);
        }
    }

    /* The auto-lock/lockout/input-timeout handlers above can set a notice and
       update s_last_activity_ms. Refresh again before the screen-sleep test so
       a newer timestamp never causes an unsigned underflow. */
    now = SysTick_GetMs();

    if ((s_state == APP_STATE_LOCKED) && (s_screen_on != 0U) &&
        ((uint32_t)(now - s_last_activity_ms) >= APP_SCREEN_TIMEOUT_MS))
    {
        App_SleepScreen();
    }

    if ((s_display_dirty != 0U) && (s_screen_on != 0U))
    {
        App_Render();
        s_display_dirty = 0U;
    }

    if ((s_screen_on == 0U) && (s_display_dirty == 0U))
    {
        __WFI();
    }
}

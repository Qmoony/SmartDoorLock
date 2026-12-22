#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "storage.h"
#include "sys_tick.h"
#include "sys_uart.h"
#include "bsp_keypad.h"
#include "bsp_oled.h"
#include "bsp_rfid.h"
#include "bsp_hc06.h"
#include "bsp_as608.h"

static int g_tests_run = 0;
static int g_tests_failed = 0;

static uint32_t g_now_ms = 0;
static uint8_t g_key = 0;
static uint8_t g_relay = 0;
static uint8_t g_oled[8][24];
static uint8_t g_oled_on = 1;
static uint32_t g_oled_on_count = 0;
static uint32_t g_oled_off_count = 0;
static char g_uart_log[8192];
static uint16_t g_uart_log_len = 0;
static char g_hc06_log[4096];
static uint16_t g_hc06_log_len = 0;
static AppConfig_t g_config;
static uint32_t g_save_count = 0;

static uint8_t g_card_present_sim = 0;
static uint8_t g_card_uid[4] = {0x12, 0x34, 0x56, 0x78};

static uint8_t g_fp_available = 1;
static uint8_t g_fp_init_success = 1;
static uint8_t g_save_success = 1U;
static uint8_t g_fp_image = 0;
static uint8_t g_fp_search_ok = 0;
static uint16_t g_fp_search_page = 0;
static uint32_t g_fp_store_calls = 0;
static uint32_t g_fp_delete_calls = 0;
static uint32_t g_fp_regmodel_calls = 0;

static uint8_t g_bt_rx[128];
static uint16_t g_bt_rx_head = 0;
static uint16_t g_bt_rx_tail = 0;

/* ---- mock UART / tick ---- */

uint32_t SysTick_GetMs(void)
{
    return g_now_ms;
}

void SysTick_DelayMs(uint32_t ms)
{
    g_now_ms += ms;
}

static void append_text(char *dst, uint16_t *length, uint16_t capacity,
                        const char *text)
{
    while ((*text != '\0') && ((uint16_t)(*length + 1U) < capacity))
    {
        dst[*length] = *text;
        (*length)++;
        text++;
    }
    dst[*length] = '\0';
}

void SysUart_SendString(SysUart_t *uart, const char *str)
{
    (void)uart;
    append_text(g_uart_log, &g_uart_log_len, (uint16_t)sizeof(g_uart_log), str);
}

SysUart_t SysUart1;

/* ---- mock hardware ---- */

void BspKeypad_Init(void) {}
uint8_t BspKeypad_Scan(void)
{
    uint8_t key = g_key;
    g_key = 0;
    return key;
}

void BspRelay_Init(void) {}
void BspRelay_Set(uint8_t on)
{
    g_relay = (on != 0U) ? 1U : 0U;
}
uint8_t BspRelay_Get(void)
{
    return g_relay;
}

void BspOled_Init(void) {}
void BspOled_DisplayOn(void)
{
    g_oled_on = 1U;
    g_oled_on_count++;
}
void BspOled_DisplayOff(void)
{
    g_oled_on = 0U;
    g_oled_off_count++;
}
void BspOled_Clear(void)
{
    memset(g_oled, 0, sizeof(g_oled));
}
void BspOled_Refresh(void) {}
void BspOled_ShowString(uint8_t x, uint8_t page, const char *str)
{
    uint8_t i = 0;

    if ((page >= 8U) || (x >= 24U))
    {
        return;
    }

    while ((str[i] != '\0') && ((uint8_t)(x + i) < 23U))
    {
        g_oled[page][x + i] = (uint8_t)str[i];
        i++;
    }
    g_oled[page][x + i] = 0;
}

void BspRfid_Init(void) {}
uint8_t BspRfid_ReadUid(uint8_t uid[4])
{
    if (g_card_present_sim == 0U)
    {
        return 0;
    }

    memcpy(uid, g_card_uid, 4U);

    /* Simulate a real RC522 read taking longer than the loop-start timestamp.
       This reproduces the stale-now timing bug if the firmware does not
       refresh its timestamp before comparing elapsed times. */
    g_now_ms += 2U;
    return 1;
}

void BspHc06_Init(void) {}
void BspHc06_SendString(const char *str)
{
    append_text(g_hc06_log, &g_hc06_log_len, (uint16_t)sizeof(g_hc06_log), str);
}
uint8_t BspHc06_ReadByte(uint8_t *data)
{
    if (g_bt_rx_head >= g_bt_rx_tail)
    {
        return 0;
    }

    *data = g_bt_rx[g_bt_rx_head];
    g_bt_rx_head++;
    return 1;
}

uint8_t BspAs608_Init(void)
{
    g_fp_available = g_fp_init_success;
    return g_fp_available;
}
uint8_t BspAs608_IsAvailable(void)
{
    return g_fp_available;
}
uint8_t BspAs608_GetImage(void)
{
    return g_fp_image;
}
uint8_t BspAs608_Image2Tz(uint8_t buffer)
{
    (void)buffer;
    return 1;
}
uint8_t BspAs608_Search(uint16_t *page, uint16_t *score)
{
    if ((g_fp_search_ok == 0U) || (page == 0) || (score == 0))
    {
        return 0;
    }

    *page = g_fp_search_page;
    *score = 100U;
    return 1;
}
uint8_t BspAs608_RegModel(void)
{
    g_fp_regmodel_calls++;
    return 1;
}
uint8_t BspAs608_StoreModel(uint16_t page)
{
    (void)page;
    g_fp_store_calls++;
    return 1;
}
uint8_t BspAs608_DeleteModel(uint16_t page, uint16_t count)
{
    (void)page;
    (void)count;
    g_fp_delete_calls++;
    return 1;
}

AppConfig_t *Storage_Get(void)
{
    return &g_config;
}
uint8_t Storage_Save(void)
{
    g_save_count++;
    return g_save_success;
}

/* ---- simulation helpers ---- */

static void advance_ms(uint32_t ms)
{
    while (ms >= 10U)
    {
        g_now_ms += 10U;
        App_Loop();
        ms -= 10U;
    }
    if (ms != 0U)
    {
        g_now_ms += ms;
        App_Loop();
    }
}

static void send_key(uint8_t key)
{
    g_key = key;
    advance_ms(10U);
}

static void send_text(const char *text)
{
    while (*text != '\0')
    {
        send_key((uint8_t)*text);
        text++;
    }
}

static void bt_queue(const char *text)
{
    while (*text != '\0')
    {
        if (g_bt_rx_tail < (uint16_t)sizeof(g_bt_rx))
        {
            g_bt_rx[g_bt_rx_tail] = (uint8_t)*text;
            g_bt_rx_tail++;
        }
        text++;
    }
}

static void clear_bt_log(void)
{
    g_hc06_log_len = 0U;
    g_hc06_log[0] = '\0';
}

static void bt_command(const char *text)
{
    g_bt_rx_head = 0U;
    g_bt_rx_tail = 0U;
    clear_bt_log();
    bt_queue(text);
    advance_ms(10U);
}

static void reset_system(void)
{
    memset(&g_config, 0, sizeof(g_config));
    memcpy(g_config.admin_password, "123456", 6U);
    memcpy(g_config.user_password, "654321", 6U);
    g_config.auto_lock_seconds = 5U;

    g_now_ms = 0;
    g_key = 0;
    g_relay = 0;
    memset(g_oled, 0, sizeof(g_oled));
    g_oled_on = 1U;
    g_oled_on_count = 0;
    g_oled_off_count = 0;
    memset(g_uart_log, 0, sizeof(g_uart_log));
    g_uart_log_len = 0;
    memset(g_hc06_log, 0, sizeof(g_hc06_log));
    g_hc06_log_len = 0;
    g_save_count = 0;
    g_save_success = 1U;

    g_card_present_sim = 0;
    memset(g_card_uid, 0x12, 4U);

    g_fp_available = 1U;
    g_fp_init_success = 1U;
    g_fp_image = 0U;
    g_fp_search_ok = 0U;
    g_fp_search_page = 0U;
    g_fp_store_calls = 0;
    g_fp_delete_calls = 0;
    g_fp_regmodel_calls = 0;

    g_bt_rx_head = 0;
    g_bt_rx_tail = 0;

    App_Init();
    advance_ms(600U);
}

static void present_card(const uint8_t uid[4])
{
    memcpy(g_card_uid, uid, 4U);
    g_card_present_sim = 1U;
    advance_ms(200U);
}

static void remove_card(void)
{
    g_card_present_sim = 0U;
    advance_ms(600U);
}

static int screen_has(uint8_t page, const char *text)
{
    if ((page >= 8U) || (text == 0))
    {
        return 0;
    }

    return (strstr((const char *)g_oled[page], text) != 0) ? 1 : 0;
}

static void check(const char *name, int condition)
{
    g_tests_run++;
    if (condition != 0)
    {
        printf("PASS: %s\n", name);
    }
    else
    {
        g_tests_failed++;
        printf("FAIL: %s\n", name);
    }
}

/* ---- test cases ---- */

static void test_passwords(void)
{
    reset_system();

    check("boot screen is locked", screen_has(2U, "LOCKED"));
    check("boot relay is off", g_relay == 0U);

    send_text("654321#");
    check("user password unlocks", g_relay == 1U);
    check("user unlock screen", screen_has(2U, "UNLOCKED"));
    check("password unlock source", screen_has(3U, "BY PASSWORD"));

    advance_ms(5000U);
    check("auto-lock after 5 seconds", g_relay == 0U);
    check("auto-lock screen", screen_has(2U, "LOCKED"));

    send_text("9912345622#");
    check("virtual password unlocks", g_relay == 1U);
    advance_ms(5000U);

    send_text("A");
    send_text("654321#");
    check("user password rejected for admin menu", screen_has(7U, "WRONG ADMIN PWD"));
    check("admin menu not entered", screen_has(0U, "SMART LOCK"));
}

static void test_lockout(void)
{
    uint8_t i;

    reset_system();

    for (i = 0; i < 5U; i++)
    {
        send_text("000000#");
    }

    check("five failures enter lockout", screen_has(2U, "TOO MANY TRIES"));
    advance_ms(1000U);
    check("lockout countdown is shown", screen_has(4U, "WAIT"));
    advance_ms(60000U);
    check("lockout expires", screen_has(2U, "LOCKED"));

    send_text("123456#");
    check("can unlock after lockout", g_relay == 1U);
}

static void test_admin_menu(void)
{
    reset_system();

    send_text("A");
    send_text("123456#");
    check("admin password opens menu", screen_has(0U, "MENU"));
    check("menu shows password option", screen_has(1U, "1 ADMIN PWD"));

    send_text("1");
    send_text("222222#");
    send_text("222222#");
    check("admin password saved", screen_has(7U, "PASSWORD SAVED"));
    check("admin password changed in config",
          memcmp(g_config.admin_password, "222222", 6U) == 0);
    check("flash save requested", g_save_count > 0U);

    send_text("6");
    check("menu exits to locked", screen_has(2U, "LOCKED"));

    send_text("222222#");
    check("new admin password unlocks", g_relay == 1U);
}

static void test_card(void)
{
    const uint8_t uid[4] = {0x12, 0x34, 0x56, 0x78};
    const uint8_t unknown[4] = {0xDE, 0xAD, 0xBE, 0xEF};

    reset_system();

    send_text("A");
    send_text("123456#");
    send_text("3");
    check("card add prompt", screen_has(0U, "ADD CARD"));

    present_card(uid);
    check("card added", g_config.card_count == 1U);
    check("card added notice", screen_has(7U, "CARD ADDED"));

    send_text("6");
    remove_card();
    present_card(uid);
    check("card unlocks", g_relay == 1U);
    check("card unlock source", screen_has(3U, "BY CARD"));

    advance_ms(5000U);
    remove_card();

    present_card(unknown);
    check("unknown card does not unlock", g_relay == 0U);
    check("unknown card notice", screen_has(7U, "UNKNOWN CARD"));

    remove_card();
    send_text("A");
    send_text("123456#");
    send_text("4");
    check("card delete screen", screen_has(0U, "DEL CARD"));
    send_text("1");
    check("card deleted", g_config.card_count == 0U);
    check("card deleted notice", screen_has(7U, "CARD DELETED"));
}

static void test_fingerprint(void)
{
    reset_system();

    send_text("A");
    send_text("123456#");
    send_text("5");
    check("fingerprint menu opens", screen_has(0U, "FP MENU"));

    send_text("1");
    check("fingerprint enroll prompt", screen_has(0U, "FP ENROLL"));
    check("fingerprint first capture prompt", screen_has(2U, "PLACE FINGER"));

    g_fp_image = 1U;
    advance_ms(600U);
    check("fingerprint enrolled", g_config.fingerprint_count == 1U);
    check("fingerprint saved notice", screen_has(7U, "FP SAVED"));
    check("fingerprint template stored", g_fp_store_calls == 1U);
    check("fingerprint merge requested", g_fp_regmodel_calls == 1U);
    g_fp_image = 0U;

    send_text("3");
    send_text("6");
    check("locked after fingerprint menu", screen_has(2U, "LOCKED"));

    g_fp_image = 1U;
    g_fp_search_ok = 1U;
    g_fp_search_page = 0U;
    advance_ms(300U);
    check("fingerprint unlocks", g_relay == 1U);
    check("fingerprint unlock source", screen_has(3U, "BY FINGERPRINT"));
    g_fp_image = 0U;
    g_fp_search_ok = 0U;

    advance_ms(5000U);
    send_text("A");
    send_text("123456#");
    send_text("5");
    send_text("2");
    check("fingerprint delete screen", screen_has(0U, "FP DELETE"));
    send_text("0");
    check("fingerprint deleted", g_config.fingerprint_count == 0U);
    check("fingerprint deleted notice", screen_has(7U, "FP DELETED"));
}

static void test_bluetooth(void)
{
    reset_system();

    bt_queue("STATUS\r\n");
    advance_ms(10U);
    check("bluetooth status locked", strstr(g_hc06_log, "STATE: LOCKED") != 0);

    g_hc06_log_len = 0;
    g_hc06_log[0] = '\0';
    bt_queue("OPEN 123456\r\n");
    advance_ms(10U);
    check("bluetooth password unlocks", g_relay == 1U);
    check("bluetooth unlock response", strstr(g_hc06_log, "OK: UNLOCKED") != 0);
    check("bluetooth unlock source",
          strstr(g_uart_log, "UNLOCK BY BLUETOOTH") != 0);

    g_hc06_log_len = 0;
    g_hc06_log[0] = '\0';
    bt_queue("LOCK\r\n");
    advance_ms(10U);
    check("bluetooth lock locks", g_relay == 0U);
    check("bluetooth lock response", strstr(g_hc06_log, "OK: LOCKED") != 0);

    g_hc06_log_len = 0;
    g_hc06_log[0] = '\0';
    bt_queue("OPEN 000000\r\n");
    advance_ms(10U);
    check("bluetooth wrong password rejected", g_relay == 0U);
    check("bluetooth wrong password response",
          strstr(g_hc06_log, "ERR: PASSWORD") != 0);
}

static void test_bluetooth_admin_session(void)
{
    reset_system();

    bt_command("CARD LIST\r\n");
    check("bt management requires auth", strstr(g_hc06_log, "ERR: AUTH") != 0);

    bt_command("PASSWD ADMIN 111111 111111\r\n");
    check("bt password change requires auth", strstr(g_hc06_log, "ERR: AUTH") != 0);
    check("bt unauthenticated password unchanged",
          memcmp(g_config.admin_password, "123456", 6U) == 0);

    bt_command("AUTH 654321\r\n");
    check("bt auth rejects user password", strstr(g_hc06_log, "ERR: PASSWORD") != 0);
    bt_command("CARD LIST\r\n");
    check("bt failed auth gives no session", strstr(g_hc06_log, "ERR: AUTH") != 0);

    bt_command("AUTH 123456\r\n");
    check("bt admin auth accepted", strstr(g_hc06_log, "OK: ADMIN") != 0);
    check("bt admin auth does not unlock", g_relay == 0U);
    check("bt admin auth does not open menu", screen_has(0U, "SMART LOCK") != 0);

    bt_command("LOGOUT\r\n");
    check("bt logout accepted", strstr(g_hc06_log, "OK: LOGOUT") != 0);
    bt_command("CARD LIST\r\n");
    check("bt logout ends session", strstr(g_hc06_log, "ERR: AUTH") != 0);

    bt_command("AUTH 123456\r\n");
    advance_ms(30000U);
    bt_command("CARD LIST\r\n");
    check("bt admin session expires after idle timeout",
          strstr(g_hc06_log, "ERR: AUTH") != 0);

    bt_command("AUTH 123456\r\n");
    advance_ms(20000U);
    bt_command("CARD LIST\r\n");
    check("bt admin session refreshes on command",
          strstr(g_hc06_log, "CARDS: 0") != 0);
    advance_ms(20000U);
    bt_command("CARD LIST\r\n");
    check("bt admin session stays alive after refresh",
          strstr(g_hc06_log, "CARDS: 0") != 0);

    bt_command("OPEN 654321\r\n");
    check("bt open with active admin session unlocks", g_relay == 1U);
    bt_command("CARD LIST\r\n");
    check("bt admin session ends after unlock", strstr(g_hc06_log, "ERR: AUTH") != 0);
    bt_command("AUTH 123456\r\n");
    check("bt auth rejected while unlocked", strstr(g_hc06_log, "ERR: BUSY") != 0);
    bt_command("LOCK\r\n");
    bt_command("CARD LIST\r\n");
    check("bt admin session does not revive after relock",
          strstr(g_hc06_log, "ERR: AUTH") != 0);
}

static void test_bluetooth_admin_commands(void)
{
    uint32_t saves_before;
    uint32_t fp_deletes_before;

    reset_system();

    g_config.card_count = 2U;
    memcpy(g_config.card_uids[0], "\x12\x34\x56\x78", 4U);
    memcpy(g_config.card_uids[1], "\xA1\xB2\xC3\xD4", 4U);
    g_config.fingerprint_count = 2U;
    g_config.fingerprint_ids[0] = 0U;
    g_config.fingerprint_ids[1] = 5U;

    bt_command("AUTH 123456\r\n");
    check("bt admin auth before management", strstr(g_hc06_log, "OK: ADMIN") != 0);

    bt_command("CARD LIST\r\n");
    check("bt card list count", strstr(g_hc06_log, "CARDS: 2") != 0);
    check("bt card list first uid", strstr(g_hc06_log, "CARD 1: 12345678") != 0);
    check("bt card list second uid", strstr(g_hc06_log, "CARD 2: A1B2C3D4") != 0);
    check("bt card list keeps lock screen", screen_has(2U, "LOCKED") != 0);

    saves_before = g_save_count;
    bt_command("CARD DEL 1\r\n");
    check("bt card delete response", strstr(g_hc06_log, "OK: CARD DELETED") != 0);
    check("bt card delete count", g_config.card_count == 1U);
    check("bt card delete shifts list",
          memcmp(g_config.card_uids[0], "\xA1\xB2\xC3\xD4", 4U) == 0);
    check("bt card delete persisted", g_save_count == (saves_before + 1U));
    check("bt card delete keeps lock screen", screen_has(2U, "LOCKED") != 0);

    saves_before = g_save_count;
    bt_command("CARD DEL 2\r\n");
    check("bt card delete invalid index", strstr(g_hc06_log, "ERR: CARD") != 0);
    check("bt invalid card delete does not save", g_save_count == saves_before);

    bt_command("CARD DEL 9\r\n");
    check("bt card delete invalid number", strstr(g_hc06_log, "ERR: CARD") != 0);

    bt_command("FP LIST\r\n");
    check("bt fingerprint list count", strstr(g_hc06_log, "FINGERPRINTS: 2") != 0);
    check("bt fingerprint list first id", strstr(g_hc06_log, "FP 0") != 0);
    check("bt fingerprint list second id", strstr(g_hc06_log, "FP 5") != 0);

    saves_before = g_save_count;
    fp_deletes_before = g_fp_delete_calls;
    bt_command("FP DEL 0\r\n");
    check("bt fingerprint delete response", strstr(g_hc06_log, "OK: FP DELETED") != 0);
    check("bt fingerprint delete calls module",
          g_fp_delete_calls == (fp_deletes_before + 1U));
    check("bt fingerprint delete count", g_config.fingerprint_count == 1U);
    check("bt fingerprint delete keeps remaining id", g_config.fingerprint_ids[0] == 5U);
    check("bt fingerprint delete persisted", g_save_count == (saves_before + 1U));

    saves_before = g_save_count;
    fp_deletes_before = g_fp_delete_calls;
    bt_command("FP DEL 7\r\n");
    check("bt unknown fingerprint rejected", strstr(g_hc06_log, "ERR: FP") != 0);
    check("bt unknown fingerprint does not save", g_save_count == saves_before);
    check("bt unknown fingerprint does not delete module",
          g_fp_delete_calls == fp_deletes_before);

    g_fp_available = 0U;
    saves_before = g_save_count;
    fp_deletes_before = g_fp_delete_calls;
    bt_command("FP DEL 5\r\n");
    check("bt fingerprint delete requires module", strstr(g_hc06_log, "ERR: FP") != 0);
    check("bt unavailable fingerprint does not change whitelist",
          g_config.fingerprint_count == 1U);
    check("bt unavailable fingerprint does not save", g_save_count == saves_before);
    check("bt unavailable fingerprint does not call module",
          g_fp_delete_calls == fp_deletes_before);

    bt_command("PASSWD USER 333333 333333\r\n");
    check("bt user password change response",
          strstr(g_hc06_log, "OK: USER PASSWORD") != 0);
    check("bt user password changed",
          memcmp(g_config.user_password, "333333", 6U) == 0);

    bt_command("PASSWD USER 444444 444445\r\n");
    check("bt password confirmation mismatch",
          strstr(g_hc06_log, "ERR: MISMATCH") != 0);
    check("bt mismatched user password not saved",
          memcmp(g_config.user_password, "333333", 6U) == 0);

    bt_command("PASSWD ADMIN 222222 222222\r\n");
    check("bt admin password change response",
          strstr(g_hc06_log, "OK: ADMIN PASSWORD") != 0);
    check("bt admin password changed",
          memcmp(g_config.admin_password, "222222", 6U) == 0);

    bt_command("PASSWD ADMIN 12345 12345\r\n");
    check("bt short password rejected", strstr(g_hc06_log, "ERR: FORMAT") != 0);
    check("bt short password not saved",
          memcmp(g_config.admin_password, "222222", 6U) == 0);

    bt_command("OPEN 333333\r\n");
    check("bt changed user password unlocks", g_relay == 1U);
    bt_command("CARD LIST\r\n");
    check("bt admin session ends after changed password open",
          strstr(g_hc06_log, "ERR: AUTH") != 0);
    bt_command("LOCK\r\n");

    send_text("A");
    send_text("222222#");
    check("bt changed admin password works on keypad", screen_has(0U, "MENU") != 0);
}

static void test_bluetooth_fingerprint_add(void)
{
    reset_system();

    g_config.fingerprint_count = 1U;
    g_config.fingerprint_ids[0] = 5U;

    bt_command("FP ADD\r\n");
    check("bt fp add requires auth", strstr(g_hc06_log, "ERR: AUTH") != 0);

    bt_command("AUTH 123456\r\n");
    bt_command("FP ADD\r\n");
    check("bt fp add starts", strstr(g_hc06_log, "OK: FP START 0") != 0);
    check("bt fp add prompts first", strstr(g_hc06_log, "FP PLACE 1") != 0);
    check("bt fp add does not save early",
          (g_config.fingerprint_count == 1U) && (g_save_count == 0U));
    check("bt fp add keeps existing template", g_config.fingerprint_ids[0] == 5U);

    bt_command("FP ADD\r\n");
    check("bt fp add busy while active", strstr(g_hc06_log, "ERR: BUSY") != 0);

    g_fp_image = 1U;
    g_fp_search_ok = 1U;
    g_fp_search_page = 5U;
    advance_ms(300U);
    check("bt fp add suspends local unlock", g_relay == 0U);

    g_fp_image = 0U;
    bt_command("FP CAPTURE\r\n");
    check("bt fp capture no finger", strstr(g_hc06_log, "ERR: FP") != 0);
    check("bt fp capture no finger does not save",
          g_config.fingerprint_count == 1U);

    g_fp_image = 1U;
    bt_command("FP CAPTURE\r\n");
    check("bt fp first capture response",
          strstr(g_hc06_log, "OK: FP CAPTURED 1") != 0);
    check("bt fp asks second finger",
          strstr(g_hc06_log, "FP PLACE 2") != 0);
    check("bt fp first capture does not save",
          (g_config.fingerprint_count == 1U) && (g_save_count == 0U));

    bt_command("FP CAPTURE\r\n");
    check("bt fp add success", strstr(g_hc06_log, "OK: FP ADDED 0") != 0);
    check("bt fp add count", g_config.fingerprint_count == 2U);
    check("bt fp add stores id 0", g_config.fingerprint_ids[1] == 0U);
    check("bt fp add saves once", g_save_count == 1U);
    check("bt fp add merges and stores",
          (g_fp_regmodel_calls == 1U) && (g_fp_store_calls == 1U));

    bt_command("FP LIST\r\n");
    check("bt fp add appears in list", strstr(g_hc06_log, "FINGERPRINTS: 2") != 0);
    check("bt fp add list includes new id", strstr(g_hc06_log, "FP 0") != 0);

    g_fp_search_ok = 1U;
    g_fp_search_page = 0U;
    g_fp_image = 1U;
    advance_ms(300U);
    check("bt fp add waits for release", g_relay == 0U);

    g_fp_image = 0U;
    advance_ms(300U);
    g_fp_search_ok = 1U;
    g_fp_search_page = 0U;
    g_fp_image = 1U;
    advance_ms(300U);
    check("bt added fingerprint unlocks locally", g_relay == 1U);
    check("bt added fingerprint source",
          screen_has(3U, "BY FINGERPRINT") != 0);
}

static void test_bluetooth_fingerprint_add_errors(void)
{
    uint8_t i;

    reset_system();
    g_fp_available = 0U;
    bt_command("AUTH 123456\r\n");
    bt_command("FP ADD\r\n");
    check("bt fp add requires module", strstr(g_hc06_log, "ERR: FP") != 0);

    reset_system();
    for (i = 0U; i < STORAGE_MAX_FINGERPRINTS; i++)
    {
        g_config.fingerprint_ids[i] = i;
    }
    g_config.fingerprint_count = STORAGE_MAX_FINGERPRINTS;
    bt_command("AUTH 123456\r\n");
    bt_command("FP ADD\r\n");
    check("bt fp add full", strstr(g_hc06_log, "ERR: FP FULL") != 0);
    check("bt fp add full does not save",
          g_save_count == 0U);

    reset_system();
    bt_command("AUTH 123456\r\n");
    bt_command("FP ADD\r\n");
    bt_command("FP CANCEL\r\n");
    check("bt fp cancel response", strstr(g_hc06_log, "OK: FP CANCEL") != 0);
    check("bt fp cancel does not save",
          (g_config.fingerprint_count == 0U) && (g_save_count == 0U));
    advance_ms(200U);
    bt_command("FP CAPTURE\r\n");
    check("bt fp capture after cancel", strstr(g_hc06_log, "ERR: FP") != 0);

    reset_system();
    bt_command("AUTH 123456\r\n");
    bt_command("FP ADD\r\n");
    advance_ms(31000U);
    bt_command("FP CAPTURE\r\n");
    check("bt fp session expiry requires auth",
          strstr(g_hc06_log, "ERR: AUTH") != 0);
    bt_command("AUTH 123456\r\n");
    bt_command("FP CAPTURE\r\n");
    check("bt fp session expiry clears context",
          strstr(g_hc06_log, "ERR: FP") != 0);

    reset_system();
    g_save_success = 0U;
    bt_command("AUTH 123456\r\n");
    bt_command("FP ADD\r\n");
    g_fp_image = 1U;
    bt_command("FP CAPTURE\r\n");
    bt_command("FP CAPTURE\r\n");
    check("bt fp save failure response", strstr(g_hc06_log, "ERR: SAVE") != 0);
    check("bt fp save failure rollback",
          (g_config.fingerprint_count == 0U) && (g_save_count == 1U));
    check("bt fp save failure deletes module", g_fp_delete_calls == 2U);
}

static void test_bluetooth_global_lockout(void)
{
    uint8_t i;

    reset_system();

    for (i = 0U; i < 4U; i++)
    {
        bt_command("AUTH 000000\r\n");
    }
    check("four bt auth failures leave locked",
          screen_has(2U, "LOCKED") != 0);

    bt_command("AUTH 123456\r\n");
    check("valid bt admin auth resets failures",
          strstr(g_hc06_log, "OK: ADMIN") != 0);
    bt_command("OPEN 000000\r\n");
    check("bt failure after reset does not lock out",
          screen_has(2U, "LOCKED") != 0);

    reset_system();

    for (i = 0U; i < 4U; i++)
    {
        send_text("000000#");
    }
    bt_command("OPEN 000000\r\n");
    check("bt failure completes global five-count",
          screen_has(2U, "TOO MANY TRIES") != 0);
    check("bt fifth failure response", strstr(g_hc06_log, "ERR: LOCKOUT") != 0);
    bt_command("AUTH 123456\r\n");
    check("bt auth blocked during lockout", strstr(g_hc06_log, "ERR: BUSY") != 0);
    send_text("654321#");
    check("keypad cannot unlock during lockout", g_relay == 0U);

    reset_system();

    for (i = 0U; i < 5U; i++)
    {
        bt_command("AUTH 12345\r\n");
    }
    check("malformed bt passwords count toward lockout",
          screen_has(2U, "TOO MANY TRIES") != 0);

    reset_system();

    bt_command("OPEN 9912345622\r\n");
    check("bt virtual password rejected", g_relay == 0U);
    bt_command("AUTH 9912345622\r\n");
    check("bt virtual admin password rejected",
          strstr(g_hc06_log, "ERR: PASSWORD") != 0);
}

static void test_low_power(void)
{
    reset_system();

    check("display starts on", g_oled_on == 1U);
    advance_ms(30000U);
    check("display turns off after idle", g_oled_on == 0U);
    check("display off command issued", g_oled_off_count > 0U);

    send_key('*');
    check("key wakes display", g_oled_on == 1U);
}

/* Exact whole-screen characterisations; the "|" separates OLED pages 0..7. */
static void check_frame(const char *name, const char *expected)
{
    char actual[200];
    uint16_t length = 0U;
    uint8_t i;

    for (i = 0U; i < 8U; i++)
    {
        const char *row = (const char *)g_oled[i];
        if (i != 0U)
        {
            actual[length] = '|';
            length++;
        }
        while ((*row != '\0') && (length < (uint16_t)(sizeof(actual) - 2U)))
        {
            actual[length] = *row;
            length++;
            row++;
        }
    }
    actual[length] = '\0';

    check(name, strcmp(actual, expected) == 0);
    if (strcmp(actual, expected) != 0)
    {
        printf("  expected: %s\n  actual:   %s\n", expected, actual);
    }
}

static void check_bt_exact(const char *name, const char *expected)
{
    check(name, strcmp(g_hc06_log, expected) == 0);
    if (strcmp(g_hc06_log, expected) != 0)
    {
        printf("  expected: %s  actual: %s\n", expected, g_hc06_log);
    }
}

static void test_screen_snapshots(void)
{
    uint8_t i;

    reset_system();
    check_frame("snapshot locked",
        "SMART LOCK||LOCKED||ENTER CODE||A: MENU|");
    send_key('1');
    send_key('2');
    check_frame("snapshot password mask",
        "SMART LOCK||PASSWORD||**||#=OK *=CLR B=BACK|");
    reset_system();
    send_key('A');
    check_frame("snapshot admin auth",
        "SMART LOCK||ADMIN PASSWORD||||#=OK *=CLR B=BACK|");
    reset_system();
    send_text("A123#");
    check_frame("snapshot admin wrong notice",
        "SMART LOCK||LOCKED||ENTER CODE||A: MENU|WRONG ADMIN PWD");
    reset_system();
    send_text("123456#");
    check_frame("snapshot unlocked password",
        "SMART LOCK||UNLOCKED|BY PASSWORD||AUTO LOCK 5s||#: LOCK");
    advance_ms(1100U);
    check_frame("snapshot unlocked countdown",
        "SMART LOCK||UNLOCKED|BY PASSWORD||AUTO LOCK 4s||#: LOCK");
    reset_system();
    send_text("A123456#");
    check_frame("snapshot menu",
        "MENU|1 ADMIN PWD|2 USER PWD|3 ADD CARD|4 DEL CARD|5 FP MENU|6 EXIT|");
    send_key('1');
    check_frame("snapshot admin new",
        "SETTINGS||NEW ADMIN PWD||||#=OK B=BACK|");
    send_text("222222#");
    check_frame("snapshot admin confirm",
        "SETTINGS||CONFIRM ADMIN||||#=OK B=BACK|");
    reset_system();
    send_text("A123456#2");
    check_frame("snapshot user new",
        "SETTINGS||NEW USER PWD||||#=OK B=BACK|");
    send_text("222222#");
    check_frame("snapshot user confirm",
        "SETTINGS||CONFIRM USER||||#=OK B=BACK|");
    reset_system();
    send_text("A123456#3");
    check_frame("snapshot card add swipe",
        "ADD CARD||SWIPE CARD||B: BACK|||");
    reset_system();
    present_card(g_card_uid);
    send_text("A123456#3");
    check_frame("snapshot card add remove",
        "ADD CARD||REMOVE CARD||B: BACK|||");
    reset_system();
    send_text("A123456#4");
    check_frame("snapshot card delete empty",
        "DEL CARD||NO CARDS|||||");
    reset_system();
    g_config.card_count = 1U;
    memcpy(g_config.card_uids[0], g_card_uid, 4U);
    send_text("A123456#4");
    check_frame("snapshot card delete used",
        "DEL CARD|1: 12121212||||||");
    reset_system();
    send_text("A123456#5");
    check_frame("snapshot fp menu",
        "FP MENU|1 ENROLL|2 DELETE|3 EXIT||||");
    send_key('1');
    check_frame("snapshot fp enroll first",
        "FP ENROLL||PLACE FINGER||B: BACK|||");
    g_fp_image = 1U;
    advance_ms(160U);
    check_frame("snapshot fp enroll second",
        "FP ENROLL||PLACE AGAIN||B: BACK|||");
    reset_system();
    send_text("A123456#52");
    check_frame("snapshot fp delete empty",
        "FP DELETE||NO FINGERPRINTS|||||");
    reset_system();
    g_config.fingerprint_count = 1U;
    g_config.fingerprint_ids[0] = 3U;
    send_text("A123456#52");
    check_frame("snapshot fp delete used",
        "FP DELETE||USED: 3||ENTER ID||B: BACK|");
    reset_system();
    for (i = 0U; i < 5U; i++)
    {
        send_text("000000#");
    }
    check_frame("snapshot lockout",
        "SMART LOCK||TOO MANY TRIES||WAIT 60s|||");
    reset_system();
    bt_command("OPEN 123456\r\n");
    check_frame("snapshot unlocked bluetooth",
        "SMART LOCK||UNLOCKED|BY BLUETOOTH||AUTO LOCK 5s||#: LOCK");
    reset_system();
    memcpy(g_config.card_uids[0], g_card_uid, 4U);
    g_config.card_count = 1U;
    present_card(g_card_uid);
    check_frame("snapshot unlocked card",
        "SMART LOCK||UNLOCKED|BY CARD||AUTO LOCK 5s||#: LOCK");
    reset_system();
    g_config.fingerprint_count = 1U;
    g_config.fingerprint_ids[0] = 0U;
    g_fp_image = 1U;
    g_fp_search_ok = 1U;
    g_fp_search_page = 0U;
    advance_ms(200U);
    check_frame("snapshot unlocked fingerprint",
        "SMART LOCK||UNLOCKED|BY FINGERPRINT||AUTO LOCK 5s||#: LOCK");
}

static void test_bluetooth_snapshots(void)
{
    reset_system();
    bt_command("STATUS\r\n");
    check_bt_exact("bt exact locked status", "STATE: LOCKED\r\n");
    bt_command("BOGUS\r\n");
    check_bt_exact("bt exact unknown command", "ERR: COMMAND\r\n");
    bt_command("OPEN 000000\r\n");
    check_bt_exact("bt exact password error", "ERR: PASSWORD\r\n");
    bt_command("AUTH 123456\r\n");
    check_bt_exact("bt exact auth ok", "OK: ADMIN\r\n");
    bt_command("CARD LIST\r\n");
    check_bt_exact("bt exact empty card list", "CARDS: 0\r\n");
    bt_command("FP LIST\r\n");
    check_bt_exact("bt exact empty fp list", "FINGERPRINTS: 0\r\n");
    bt_command("LOGOUT\r\n");
    check_bt_exact("bt exact logout", "OK: LOGOUT\r\n");
}

int main(void)
{
    test_screen_snapshots();
    test_bluetooth_snapshots();
    test_passwords();
    test_lockout();
    test_admin_menu();
    test_card();
    test_fingerprint();
    test_bluetooth();
    test_bluetooth_admin_session();
    test_bluetooth_admin_commands();
    test_bluetooth_fingerprint_add();
    test_bluetooth_fingerprint_add_errors();
    test_bluetooth_global_lockout();
    test_low_power();

    printf("\n%d tests run, %d failed.\n", g_tests_run, g_tests_failed);
    return (g_tests_failed == 0) ? 0 : 1;
}

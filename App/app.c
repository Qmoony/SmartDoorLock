/*
 * app.c - 智能门锁应用层（业务状态机、凭证管理、蓝牙协议、OLED 页面）
 *
 * 运行模型：裸机前后台单线程。SysTick 每 1 ms 中断只递增毫秒计数，USART 中断只把收到
 * 的字节放入环形缓冲；本文件所有函数均在主循环上下文运行，静态 s_* 状态只由主循环改写，
 * 不需要互斥锁。App_Loop() 按“到期提示 -> 键盘 -> 门卡 -> 指纹 -> 蓝牙 -> 定时/超时 ->
 * OLED/空闲休眠”的顺序调度，耗时操作（Flash 保存、指纹协议）都在主循环同步完成。
 *
 * 计时约定：毫秒时间戳统一取自 SysTick_GetMs()。短间隔/倒计时用无符号差值
 * (uint32_t)(now - start) 并依赖回绕语义；绝对截止时间（notice/admin/lockout）用
 * (int32_t)(now - deadline) >= 0 判断到期。若处理过程中又取到更晚的时间戳，必须重新采样 now。
 *
 * 安全模型：每把锁共用一套 RAM 配置，管理员/普通密码和门卡/指纹白名单以明文保存在 Flash；
 * 有效密码、任意已登记门卡或指纹、正确蓝牙密码都可直接开锁。蓝牙管理员会话只是 RAM 中的
 * 30 秒空闲授权标志，仅允许在锁定态管理凭证，不驱动继电器；任何成功开锁、锁定超时、
 * 离开锁定态或 LOGOUT 都会使其失效。
 */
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

/* ============================== 时间、容量与协议常量 ============================== */
#define APP_PASSWORD_LENGTH PASSWORD_LENGTH /* 固定 6 位密码。 */
#define APP_MAX_INPUT_LENGTH 16U /* 本地普通/虚位密码一次最多输入的字符数。 */
#define APP_KEY_PERIOD_MS 10U    /* 键盘扫描周期（ms）。 */
#define APP_CARD_PERIOD_MS 100U  /* RC522 读卡轮询周期（ms）。 */
#define APP_FP_PERIOD_MS 150U    /* AS608 指纹轮询周期（ms）。 */
#define APP_INPUT_TIMEOUT_MS 30000U  /* 菜单/认证等非开锁交互无操作 30 s 后退出。 */
#define APP_SCREEN_TIMEOUT_MS 30000U /* 锁定待机无操作 30 s 后熄灭 OLED。 */
#define APP_CARD_MISS_LIMIT 5U       /* 连续 5 次读不到卡才确认卡已移开（去抖）。 */
#define APP_FAIL_LIMIT 5U            /* 连续认证失败达到 5 次触发全局锁定。 */
#define APP_LOCKOUT_MS 60000U        /* 认证失败锁定时长 60 s，期间所有开锁入口拒绝。 */
#define APP_BT_ADMIN_TIMEOUT_MS 30000U /* 蓝牙管理员会话空闲超时 30 s，合法管理命令会续期。 */

/* 蓝牙远程指纹录入的会话内子状态；与本地键盘菜单的 FP_ENROLL_* 状态相互独立。 */
#define APP_BT_FP_NONE 0U    /* 无进行中的蓝牙录入。 */
#define APP_BT_FP_FIRST 1U   /* 已 FP ADD 分配 ID，等待第一次 FP CAPTURE。 */
#define APP_BT_FP_SECOND 2U  /* 第一枚特征已入缓冲区 1，等待第二次 FP CAPTURE 合并存储。 */
#define APP_BT_FP_RELEASE 3U /* 本次录入刚结束，暂停本地搜索直到检测不到手指。 */

/*
 * 本地交互状态（本地键盘/读卡器/指纹/OLED 共用）。蓝牙远程管理不切入这些菜单页面，
 * 只在 LOCKED 状态下另持有独立会话；LOCKOUT 时不响应本地键盘输入。
 */
typedef enum
{
    APP_STATE_LOCKED = 0,      /* 锁定待机：可输入普通密码、按 A 进管理员认证、刷卡/指纹/蓝牙开锁。 */
    APP_STATE_PASSWORD,        /* 本地普通密码输入：最多 16 位，* 清空，# 提交，B 返回。 */
    APP_STATE_ADMIN_AUTH,      /* 本地管理员认证：最多 6 位精确匹配，# 提交，B 返回。 */
    APP_STATE_UNLOCKED,        /* 已开锁：继电器吸合，显示来源与自动回锁倒计时，# 可立即上锁。 */
    APP_STATE_MENU,            /* 本地管理员菜单：仅管理员密码认证成功后进入。 */
    APP_STATE_PASSWORD_NEW,    /* 设定管理员/普通新密码：第一遍输入并暂存。 */
    APP_STATE_PASSWORD_CONFIRM,/* 再次输入新密码；与暂存值一致才写入配置并保存。 */
    APP_STATE_CARD_ADD,        /* 等待刷卡录入新门卡；须先移开进入前就在感应区的卡。 */
    APP_STATE_CARD_DELETE,     /* 按编号选择要删除的已登记门卡。 */
    APP_STATE_FP_MENU,         /* 指纹管理子菜单：录入/删除/退出。 */
    APP_STATE_FP_ENROLL_FIRST, /* 本地指纹录入：采集第一枚指纹并生成特征到缓冲区 1。 */
    APP_STATE_FP_ENROLL_SECOND,/* 本地指纹录入：再次按压生成缓冲区 2 特征，合并后存储。 */
    APP_STATE_FP_DELETE,       /* 按模板 ID 删除已登记指纹。 */
    APP_STATE_LOCKOUT          /* 认证失败锁定：倒计时结束前拒绝全部键盘输入与凭据校验。 */
} AppState_t;

/* 开锁来源编号，同时用作 s_unlock_sources 的下标，必须与表项顺序一致。 */
#define APP_UNLOCK_PASSWORD 0U
#define APP_UNLOCK_CARD 1U
#define APP_UNLOCK_BLUETOOTH 2U
#define APP_UNLOCK_FINGERPRINT 3U

/* ============================== 应用运行状态（仅主循环访问） ============================== */
static AppConfig_t *s_config = 0; /* 指向 Storage 模块的 RAM 配置；App_Init 后非空。 */

/* 本地认证/菜单：当前状态、输入缓冲和失败计数。 */
static AppState_t s_state = APP_STATE_LOCKED;
static uint8_t s_input[APP_MAX_INPUT_LENGTH + 1U]; /* 已输入字符 + 结尾 NUL，内容为 ASCII 数字。 */
static uint8_t s_input_len = 0;                   /* s_input 中有效字符数，不含结尾 NUL。 */
static uint8_t s_temp_password[APP_PASSWORD_LENGTH]; /* 新密码第一遍输入，第二遍一致前不写入配置。 */
static uint8_t s_password_target = 0U;            /* 修改目标：0=管理员密码，1=普通用户密码。 */
static uint8_t s_fail_count = 0;                  /* 本地密码与蓝牙 AUTH/OPEN 共用的连续失败次数。 */
static uint8_t s_unlock_source = APP_UNLOCK_PASSWORD; /* 最近一次有效开锁来源，用于屏幕与日志。 */

/* 门卡在场消抖：初始化视为“在场且忽略”，必须先确认卡离开，再重新贴卡才触发事件。 */
static uint8_t s_card_present = 1; /* 消抖后的卡在场标志：1 在场/尚未确认离开，0 已离开。 */
static uint8_t s_card_ignore = 1;  /* 1 忽略当前这次在场（防止开机或刷卡中途重复处理）；确认离开后清零。 */
static uint8_t s_card_misses = 0;  /* 连续读卡失败的轮询次数，用于确认卡已移开。 */

/* 显示调度：缓存上一秒数以限制重绘，dirty 标志按需整屏刷新。 */
static uint8_t s_countdown_last = 0xFFU; /* 上次显示的倒计时秒数；0xFF 为强制刷新哨兵。 */
static uint8_t s_screen_on = 1U;         /* 1 OLED 正在显示，0 已发送 DisplayOff。 */
static uint8_t s_display_dirty = 1;      /* 1 显存/界面内容需要重画并刷新；熄屏时清零。 */

/* 毫秒时间戳：轮询节拍、用户活动、开锁起点与各种绝对截止时间。 */
static uint32_t s_last_key_ms = 0;      /* 上次扫描键盘的节拍。 */
static uint32_t s_last_card_ms = 0;     /* 上次轮询 RC522 的节拍。 */
static uint32_t s_last_fp_ms = 0;       /* 上次轮询 AS608 / 离开检测的节拍。 */
static uint32_t s_last_activity_ms = 0; /* 最近一次本地交互/唤醒；用于输入超时与熄屏。 */
static uint32_t s_unlock_ms = 0;        /* 本次开锁成功的起点，用于自动回锁倒计时。 */
static uint32_t s_lockout_until = 0;    /* 认证失败锁定的绝对结束时间。 */

/* 短暂操作提示（OLED page 7）与蓝牙接收行缓冲。 */
static char s_notice[22];          /* 最多 21 个可见字符 + NUL；超出部分截断。 */
static uint32_t s_notice_until = 0;/* 提示到期时间；到期由 App_Loop 清除。 */
static char s_bt_line[40];         /* 蓝牙单行命令缓冲：最多 39 字符 + NUL，不含 CR/LF。 */
static uint8_t s_bt_line_len = 0;  /* 当前行已收字符数。 */
static uint8_t s_bt_discard = 0;   /* 当前行超长：置 1 丢弃后续字符直到行结束，避免执行截断命令。 */

/* 蓝牙管理员会话与远程指纹录入上下文，均为 RAM 状态，复位后不保留。 */
static uint8_t s_bt_admin_active = 0U; /* 是否已通过 AUTH 管理员认证；仍在有效期内由 IsValid 判定。 */
static uint32_t s_bt_admin_until = 0;  /* 会话绝对到期时间，每次授权管理命令或 AUTH 成功时顺延。 */
static uint8_t s_fp_new_id = 0;        /* 本地指纹录入为本次新模板选定的空闲槽号。 */
static uint8_t s_bt_fp_state = APP_BT_FP_NONE; /* 蓝牙录入步骤 APP_BT_FP_*。 */
static uint8_t s_bt_fp_id = 0U;        /* 蓝牙录入已分配的槽号；仅在第一步成功后暂存，结束清零。 */

static const char s_hex[] = "0123456789ABCDEF"; /* 十六进制大写字符表。 */

/* 开锁来源的展示文本：label 显示在 OLED 状态页，uart_message 输出到 USART1 日志。 */
typedef struct
{
    const char *label;
    const char *uart_message;
} AppUnlockSource_t;

static const AppUnlockSource_t s_unlock_sources[] =
{
    { "BY PASSWORD", "UNLOCK BY PASSWORD\r\n" },
    { "BY CARD", "UNLOCK BY CARD\r\n" },
    { "BY BLUETOOTH", "UNLOCK BY BLUETOOTH\r\n" },
    { "BY FINGERPRINT", "UNLOCK BY FINGERPRINT\r\n" }
};

/* 内部函数前向声明：避免为静态辅助函数调整定义顺序；定义处有具体说明。 */
static void App_SetNotice(const char *text, uint32_t duration_ms);
static void App_NoticeAfterSave(const char *success);
static void App_BtSaveReply(const char *success);
static void App_BtSendTextNumber(const char *prefix, uint32_t value,
                                 const char *suffix);
static void App_WakeScreen(void);
static void App_SleepScreen(void);
static void App_ResetInput(void);
static void App_SetState(AppState_t state);
static void App_InputAdd(uint8_t digit);
static uint8_t App_IsDigit(uint8_t key);
static uint8_t App_HandleInputEdit(uint8_t key, uint8_t max_length);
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

/*
 * 记录活动并确保屏幕处于点亮状态。每次调用都刷新 s_last_activity_ms（即使屏幕本来已亮）；
 * 若此前熄屏则补发 DisplayOn，并标脏以便主循环重画。按键、读卡、部分指纹事件与提示都会调用。
 */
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

/* 仅在屏幕当前点亮时发送 DisplayOff，同时清 dirty：熄屏期间无需重绘，唤醒时再标脏。 */
static void App_SleepScreen(void)
{
    if (s_screen_on != 0U)
    {
        s_screen_on = 0U;
        BspOled_DisplayOff();
        s_display_dirty = 0U;
    }
}

/*
 * 自动回锁或锁定倒计时显示优化：remaining 为向上取整后的剩余秒数；
 * 仅当秒数相对上次显示发生变化时标脏，避免每轮主循环都整屏刷新。0xFF 不会在正常倒计时出现。
 */
static void App_UpdateCountdown(uint32_t remaining)
{
    if (remaining != (uint32_t)s_countdown_last)
    {
        s_countdown_last = (uint8_t)remaining;
        s_display_dirty = 1;
    }
}

/* 放弃本次蓝牙指纹录入的步骤与暂存槽号（回到 NONE）；已写入模块/白名单的数据不在此撤销。 */
static void App_BtFpClear(void)
{
    s_bt_fp_state = APP_BT_FP_NONE;
    s_bt_fp_id = 0U;
}

/* 撤销蓝牙管理员会话，并同时清除进行中的远程指纹录入上下文。 */
static void App_BtAdminInvalidate(void)
{
    s_bt_admin_active = 0U;
    s_bt_admin_until = 0U;
    App_BtFpClear();
}

/* AUTH 成功或通过鉴权的管理命令调用：标记会话有效，并把 30 s 空闲截止时间从 now 起重新计算。 */
static void App_BtAdminTouch(uint32_t now)
{
    s_bt_admin_active = 1U;
    s_bt_admin_until = now + APP_BT_ADMIN_TIMEOUT_MS;
}

/*
 * 检查蓝牙管理员会话在 now 时刻是否仍有效：必须 active、门锁仍为 LOCKED 且未到截止时间。
 * 任一不满足即原地失效（含未完成的远程指纹录入）并返回 0；仅当有效才返回 1，不主动续期。
 * 截止时间用有符号差值比较，能正确处理 32 位节拍回绕。
 */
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

/*
 * 设置底行临时提示：唤醒屏幕，把 text 最多前 21 字节复制到 s_notice 并补 NUL（超长截断），
 * 以当前毫秒 + duration_ms 作为消失时间；标脏让主循环重画。仅保存指针不保存 text 本身。
 */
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

/*
 * 本地增删改的收尾：尝试把已在 RAM 中修改的配置写入 Flash，并按结果显示 success 或 SAVE FAIL，
 * 提示持续 1500 ms。注意保存失败时本函数不回滚调用方已做的 RAM 修改，只负责提示。
 */
static void App_NoticeAfterSave(const char *success)
{
    App_SetNotice((Storage_Save() != 0U) ? success : "SAVE FAIL", 1500U);
}

/* 蓝牙侧保存并应答：Storage_Save 成功发送 success，失败统一发送 "ERR: SAVE\r\n"。 */
static void App_BtSaveReply(const char *success)
{
    BspHc06_SendString((Storage_Save() != 0U) ? success : "ERR: SAVE\r\n");
}

/* 蓝牙文本应答辅助：依次发送前缀、value 的十进制文本（最多 10 位）、后缀，不额外加换行。 */
static void App_BtSendTextNumber(const char *prefix, uint32_t value,
                                 const char *suffix)
{
    char number[11];

    App_UintToText(value, number);
    BspHc06_SendString(prefix);
    BspHc06_SendString(number);
    BspHc06_SendString(suffix);
}

/* 清空输入缓冲：只重置长度和首字节结尾符，旧字符无需擦除，后续写入会覆盖。 */
static void App_ResetInput(void)
{
    s_input_len = 0;
    s_input[0] = '\0';
}

/* 切换本地状态并统一清空输入、标脏显示；不修改活动时间/提示，也不驱动继电器。 */
static void App_SetState(AppState_t state)
{
    s_state = state;
    App_ResetInput();
    s_display_dirty = 1;
}

/* ASCII 数字键判断：仅字符 '0'~'9' 返回 1。 */
static uint8_t App_IsDigit(uint8_t key)
{
    if ((key >= (uint8_t)'0') && (key <= (uint8_t)'9'))
    {
        return 1;
    }

    return 0;
}

/* 向输入缓冲追加一个字符（若未达 16 字节上限），始终维持结尾 NUL；不负责标脏。 */
static void App_InputAdd(uint8_t digit)
{
    if (s_input_len < APP_MAX_INPUT_LENGTH)
    {
        s_input[s_input_len] = digit;
        s_input_len++;
        s_input[s_input_len] = '\0';
    }
}

/*
 * 通用输入编辑：数字在未超过 max_length 时追加；'*' 清空；两者均消费并返回 1。
 * 缓冲已达上限时数字仍返回 1（按键被消费但不再追加）。'#'/'B'/其他键返回 0，
 * 由调用状态机继续解释。max_length 由调用方按用途传 6 或 16；活动时间已由 HandleKey 刷新。
 */
static uint8_t App_HandleInputEdit(uint8_t key, uint8_t max_length)
{
    if (App_IsDigit(key) != 0U)
    {
        /* 超出该场景限制的后续数字静默忽略，但仍算已处理，不会落入 #/B 分支。 */
        if (s_input_len < max_length)
        {
            App_InputAdd(key);
            s_display_dirty = 1;
        }
        return 1U;
    }

    if (key == '*')
    {
        App_ResetInput();
        s_display_dirty = 1;
        return 1U;
    }

    return 0U;
}

/*
 * 处理一次密码认证失败（本地普通/管理员入口与蓝牙 AUTH/OPEN 共用）：
 * 失败计数加一并清空当前输入；达到 5 次则进入 LOCKOUT，截止时间 now+60 s，同时撤销蓝牙会话。
 * 未达到上限则退回锁定待机并显示 message 1.5 s。计数器只在成功开锁、管理员认证成功或锁定期满时清零。
 */
static void App_AuthFailure(const char *message, uint32_t now)
{
    s_fail_count++;
    App_ResetInput();

    /* 第 5 次及以后进入全局锁定；此处直接切状态，再让循环处理倒计时直到截止。 */
    if (s_fail_count >= APP_FAIL_LIMIT)
    {
        s_state = APP_STATE_LOCKOUT;
        s_lockout_until = now + APP_LOCKOUT_MS; /* 绝对截止时间：从本次失败时刻起 60 s。 */
        s_countdown_last = 0xFFU;              /* 强制界面立即显示新的倒计时。 */
        s_display_dirty = 1;
        App_BtAdminInvalidate();               /* 进入锁定必须同时结束远程管理员会话/录入。 */
    }
    else
    {
        s_state = APP_STATE_LOCKED;
        App_SetNotice(message, 1500U);
    }
}

/*
 * 有效凭证的开锁出口，source 只能是 APP_UNLOCK_PASSWORD/CARD/BLUETOOTH/FINGERPRINT。
 * 撤销蓝牙会话、点亮屏、吸合继电器，记录开锁时刻与来源，清零失败计数并清输入/提示；
 * 屏幕显示对应 label，USART1 输出对应事件日志。自动回锁由 App_Loop 按 s_unlock_ms 计时。
 */
static void App_Unlock(uint8_t source)
{
    App_BtAdminInvalidate(); /* 离开 LOCKED 后管理员会话不得保留或复活。 */
    App_WakeScreen();
    BspRelay_Set(1);
    s_state = APP_STATE_UNLOCKED;
    s_unlock_ms = SysTick_GetMs();
    s_unlock_source = source;
    s_fail_count = 0;                 /* 任一方式成功开锁都清除共享失败计数。 */
    s_countdown_last = 0xFFU;
    s_last_activity_ms = s_unlock_ms; /* 开锁时刻作为最新活动时间；屏幕唤醒已刷新过 activity。 */
    s_notice[0] = '\0';
    s_notice_until = 0;
    App_ResetInput();
    s_display_dirty = 1;

    SysUart_SendString(&SysUart1, s_unlock_sources[source].uart_message); /* 调试口记录开锁来源。 */
}

/*
 * 上锁出口：释放继电器（电磁锁断电弹出）、回到 LOCKED、重置开锁来源与输入，并刷新活动时间。
 * 不直接设置提示或拒绝会话；调用方（自动回锁/本地 # 键/蓝牙 LOCK）各自给出反馈。
 */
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

/*
 * 进入新增门卡状态。若刷卡器上已有卡（s_card_present 非 0），先令 s_card_ignore=1，
 * 提示用户移开；只有确认离开后 PollCard 才把 ignore 清零，防止把管理员的旧卡误登记成新卡。
 */
static void App_StartAddCard(void)
{
    s_state = APP_STATE_CARD_ADD;
    s_card_ignore = s_card_present;
    s_last_activity_ms = SysTick_GetMs();
    s_notice[0] = '\0';
    s_notice_until = 0;
    s_display_dirty = 1;
}

/*
 * 将一次已确认的新 UID 录入白名单：先查容量（满提示 CARD FULL）及重复（CARD EXISTS），
 * 均回到 MENU。成功则追加 UID、增加计数、回 MENU 并保存提示 CARD ADDED/SAVE FAIL。
 * 注意：RAM 白名单在保存前已更新；若 Storage_Save 失败不回滚，只显示失败提示。
 */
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

    /* 只有校验通过才写尾部槽位；随后计数加一，使新卡立即参与白名单检查。 */
    memcpy(s_config->card_uids[s_config->card_count], uid, 4U);
    s_config->card_count++;
    now = SysTick_GetMs();
    s_state = APP_STATE_MENU;
    s_last_activity_ms = now;
    s_display_dirty = 1;

    App_NoticeAfterSave("CARD ADDED");
}

/*
 * 删除逻辑序号 index（0 基，对应屏幕/蓝牙看到的 1 基序号减一）的门卡：
 * 后续元素整体左移覆盖，最后一个有效槽清零、计数减一，然后尝试 Storage_Save。
 * 返回值即保存结果；越界返回 0。删除发生在 RAM，保存失败不回滚，因此内存可能已删而 Flash 仍是旧列表。
 */
static uint8_t App_RemoveCardAt(uint8_t index)
{
    uint8_t i;

    if (index >= s_config->card_count)
    {
        return 0U;
    }

    /* 将 index 之后的每个 UID 向前移动 4 字节，保持剩余门卡原有顺序。 */
    for (i = index; i < (uint8_t)(s_config->card_count - 1U); i++)
    {
        memcpy(s_config->card_uids[i], s_config->card_uids[i + 1U], 4U);
    }

    /* 清零腾出的尾槽并减少有效数量，使空槽不参与白名单匹配或后续写入范围。 */
    memset(s_config->card_uids[s_config->card_count - 1U], 0, 4U);
    s_config->card_count--;

    return Storage_Save();
}

/* 本地菜单删除门卡：序号无效直接返回；否则先回菜单/记录活动，再按删除并保存的结果提示。 */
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

    App_SetNotice((App_RemoveCardAt(index) != 0U) ? "CARD DELETED" : "SAVE FAIL", 1500U);
}

/* 在 RAM 门卡白名单前 card_count 项中做 4 字节精确查找：已登记返回 1，否则 0。 */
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

/*
 * 处理“新贴上卡”的解抖上升事件（PollCard 已确认从不在场变为在场）。
 * 仅在 LOCKED 且允许本次刷卡的 ignore==0 时：白名单卡直接开锁，未知卡只提示、不计失败次数；
 * 仅在 CARD_ADD 且 ignore==0 时尝试录入。其他状态（含已开锁、菜单、锁定）一律忽略刷卡。
 */
static void App_HandleCard(const uint8_t uid[4])
{
    if (s_state == APP_STATE_LOCKED)
    {
        /* 开机/进入新增前就贴在读卡区的卡已被标为忽略，必须先移开再刷。 */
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

/*
 * 处理一次本地键盘按键事件。key 为非 0 的键字符（'0'~'9'、'A'~'D'、'*'、'#'），
 * now 为 App_Loop 本轮采样时间。无论当前状态是否消费该键，都先唤醒/保持屏幕并更新活动时间，
 * 因此锁定期按任意键仍会续上熄屏计时，但业务分支不执行任何认证/输入。各状态含义见下方分支。
 */
static void App_HandleKey(uint8_t key, uint32_t now)
{
    uint8_t index;

    App_WakeScreen();
    s_last_activity_ms = now;

    switch (s_state)
    {
        /* 待机：数字作为普通密码第一位进入 PASSWORD；A 进入管理员认证；B、C、D、# 与 * 忽略。 */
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
                App_SetState(APP_STATE_ADMIN_AUTH);
            }
            break;

        /*
         * 普通开锁密码入口：数字键与 * 键由 HandleInputEdit 消费（最多 16 字节），# 提交。
         * 提交时用 MatchesAny 在两套密码上做 Contains 滑窗匹配，因此允许 6 位真实密码
         * 出现在输入的任何连续位置（虚位密码）；短于 6 位或没有匹配窗口记一次失败。
         * B 放弃输入返回待机；其他未处理键忽略。
         */
        case APP_STATE_PASSWORD:
            if (App_HandleInputEdit(key, APP_MAX_INPUT_LENGTH) != 0U)
            {
                break;
            }

            if (key == '#')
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
                App_SetState(APP_STATE_LOCKED);
            }
            break;

        /*
         * 本地管理员认证：只接受最多 6 位且必须整串精确等于管理员密码（虚位、普通用户密码都不行）。
         * 认证成功进入 MENU 并把共享失败计数清零；失败同样经 AuthFailure 计数/锁定；B 返回待机。
         */
        case APP_STATE_ADMIN_AUTH:
            if (App_HandleInputEdit(key, APP_PASSWORD_LENGTH) != 0U)
            {
                break;
            }

            if (key == '#')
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
                App_SetState(APP_STATE_LOCKED);
            }
            break;

        /* 已开锁：仅 # 手动上锁并显示 LOCKED；其余键忽略，自动回锁由主循环计时。 */
        case APP_STATE_UNLOCKED:
            if (key == '#')
            {
                App_Lock();
                App_SetNotice("LOCKED", 1000U);
            }
            break;

        /*
         * 本地管理员菜单（只有管理员密码进入）：1=改管理员密码，2=改普通密码，
         * 3=新增门卡，4=删除门卡，5=指纹管理（若缓存不可用先重新握手探测），6 或 B=退出到待机。
         * 菜单中不直接开锁；未识别的键忽略。进入子功能时按各自规则清输入或标脏。
         */
        case APP_STATE_MENU:
            if (key == '1')
            {
                App_ResetInput();
                s_password_target = 0U;
                s_state = APP_STATE_PASSWORD_NEW;
                s_display_dirty = 1;
            }
            else if (key == '2')
            {
                App_ResetInput();
                s_password_target = 1U;
                s_state = APP_STATE_PASSWORD_NEW;
                s_display_dirty = 1;
            }
            else if (key == '3')
            {
                App_StartAddCard();
            }
            else if (key == '4')
            {
                App_SetState(APP_STATE_CARD_DELETE);
            }
            else if (key == '5')
            {
                /* 指纹菜单按需重试初始化：上次不可用可能是上电时模块尚未就绪；仍失败则提示不进入。 */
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
                App_SetState(APP_STATE_LOCKED);
            }
            break;

        /*
         * 新密码第一遍：数字键与 * 键可编辑，最多 6 位。按 # 必须已满 6 位，暂存到 s_temp_password
         * 后进入 CONFIRM；不足提示 NEED 6 DIGITS 留在本状态。B 放弃修改回菜单，配置不变。
         */
        case APP_STATE_PASSWORD_NEW:
            if (App_HandleInputEdit(key, APP_PASSWORD_LENGTH) != 0U)
            {
                break;
            }

            if (key == '#')
            {
                if (s_input_len == APP_PASSWORD_LENGTH)
                {
                    memcpy(s_temp_password, s_input, APP_PASSWORD_LENGTH);
                    App_SetState(APP_STATE_PASSWORD_CONFIRM);
                }
                else
                {
                    App_SetNotice("NEED 6 DIGITS", 1500U);
                }
            }
            else if (key == 'B')
            {
                App_SetState(APP_STATE_MENU);
            }
            break;

        /*
         * 新密码第二遍：按 # 时要求已满 6 位且与第一遍暂存值完全相同，才按 s_password_target
         * 覆盖 RAM 中对应密码并尝试保存（PASSWORD SAVED / SAVE FAIL），随后回菜单。
         * 长度不足或两次不一致提示 PASSWORDS DIFFER 并回到第一遍重新输入；B 取消回菜单。
         * 注意：保存失败不回滚已覆盖的 RAM 密码；新密码立即生效，但复位后可能恢复旧密码。
         */
        case APP_STATE_PASSWORD_CONFIRM:
            if (App_HandleInputEdit(key, APP_PASSWORD_LENGTH) != 0U)
            {
                break;
            }

            if (key == '#')
            {
                if ((s_input_len == APP_PASSWORD_LENGTH) &&
                    (memcmp(s_input, s_temp_password, APP_PASSWORD_LENGTH) == 0))
                {
                    if (s_password_target == 0U)
                    {
                        memcpy(s_config->admin_password, s_temp_password, APP_PASSWORD_LENGTH);
                    }
                    else
                    {
                        memcpy(s_config->user_password, s_temp_password, APP_PASSWORD_LENGTH);
                    }

                    App_NoticeAfterSave("PASSWORD SAVED");

                    App_SetState(APP_STATE_MENU);
                }
                else
                {
                    App_SetNotice("PASSWORDS DIFFER", 1500U);
                    App_SetState(APP_STATE_PASSWORD_NEW);
                }
            }
            else if (key == 'B')
            {
                App_SetState(APP_STATE_MENU);
            }
            break;

        /* 等卡录入期间只有刷卡事件（PollCard）会新增卡；B 或 * 取消并返回菜单，其他键忽略。 */
        case APP_STATE_CARD_ADD:
            if ((key == 'B') || (key == '*'))
            {
                s_state = APP_STATE_MENU;
                s_display_dirty = 1;
            }
            break;

        /*
         * 删除门卡：键 '1'~'7' 表示屏幕上的 1 基序号，换算成 0 基下标后仅在小于 card_count 时删除；
         * 空位/无卡时按数字无动作（选中不存在序号不会提示）。B 返回菜单，其他键忽略。
         */
        case APP_STATE_CARD_DELETE:
            if ((key >= '1') && (key <= '7'))
            {
                index = (uint8_t)(key - '1'); /* 显示序号 1~7 转为数组下标 0~6。 */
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

        /* 指纹菜单：1=本地录入，2=进入删除页（模块须可用），3 或 B=返回主菜单。 */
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

        /*
         * 本地指纹录入只由 PollFingerprint 在检测到手指图像时推进；键盘仅支持 B 中止并回 FP_MENU。
         * 中止时尚未登记白名单/模板，无需回滚；其他键忽略。
         */
        case APP_STATE_FP_ENROLL_FIRST:
        case APP_STATE_FP_ENROLL_SECOND:
            if (key == 'B')
            {
                s_state = APP_STATE_FP_MENU;
                s_display_dirty = 1;
            }
            break;

        /*
         * 本地删除指纹：键 '0'~'7' 直接是模板槽号/白名单 ID（不是 1 基序号）。只有白名单中已有的
         * ID 才处理：先请求 AS608 删除单枚模板，再无条件从 RAM 白名单移除并尝试保存，回 FP_MENU。
         * 未使用的 ID 只提示 NO FP；B 返回 FP_MENU。
         */
        case APP_STATE_FP_DELETE:
            if ((key >= '0') && (key <= '7'))
            {
                index = (uint8_t)(key - '0');
                if (App_IsKnownFingerprint((uint16_t)index) != 0U)
                {
                    /* 本地删除忽略模块返回值：即使模板删除失败或保存失败，RAM 白名单也已移除该 ID；
                     * 最坏情况下模块里留下无法再通过本固件使用的旧模板。 */
                    (void)BspAs608_DeleteModel((uint16_t)index, 1U);
                    App_DeleteFingerprintId((uint16_t)index);
                    s_state = APP_STATE_FP_MENU;
                    App_NoticeAfterSave("FP DELETED");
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

        /* 失败锁定期间不处理任何本地按键；只有 App_Loop 的倒计时到期才会解除。 */
        case APP_STATE_LOCKOUT:
            break;
    }
}

/*
 * RC522 轮询（节流到每 100 ms 一次）：读卡成功先清连续失败计数；只有消抖确认“从无卡变有卡”
 * 的瞬间才调用 App_HandleCard，所以同一张卡一直放着不会重复触发，必须移开再贴上才会再次处理。
 * 读卡失败时，若此前认为在场则累计 miss，连续 5 次后才判定卡已移开（ignore 清零，
 * 新增门卡界面也借此从 REMOVE CARD 切到 SWIPE CARD）。失败计数只在“曾认为在场”时累计。
 */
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
        s_card_misses = 0; /* 任一次成功读到合法 UID 即清空离开去抖计数。 */
        if (s_card_present == 0U)
        {
            /* 只在已确认离开后的首次读卡触发业务；卡持续在场期间不重复响应。 */
            s_card_present = 1U;
            App_HandleCard(uid);
        }
    }
    /* 读卡失败：只有原状态为在场才累计连续失败；已不在场时失败不改变任何状态。 */
    else if (s_card_present != 0U)
    {
        s_card_misses++;
        if (s_card_misses >= APP_CARD_MISS_LIMIT)
        {
            /* 连续 5 次无合法卡响应才确认离场：清在场标志和计数，并解除“忽略旧卡”限制。 */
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

/* 查询 id 是否在 RAM 指纹 ID 白名单中（线性查找前 fingerprint_count 项）：是返回 1，否则 0。 */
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

/*
 * 寻找编号最小的空闲指纹槽号（0~STORAGE_MAX_FINGERPRINTS-1）：从 0 递增，遇到不在白名单的
 * 候选号即写入 *id 并返回 1；全满或 id 为 NULL 返回 0（此时不写 *id）。
 * 仅计算并返回选择，不占用槽位；实际登记要等模板存储成功后 AddFingerprintId。
 */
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

/* 把 id 追加到 RAM 白名单末尾；已存在或已达上限时无动作。不写模块、不保存 Flash。 */
static void App_AddFingerprintId(uint16_t id)
{
    if ((App_IsKnownFingerprint(id) == 0U) &&
        (s_config->fingerprint_count < STORAGE_MAX_FINGERPRINTS))
    {
        s_config->fingerprint_ids[s_config->fingerprint_count] = (uint8_t)id;
        s_config->fingerprint_count++;
    }
}

/*
 * 从 RAM 白名单删除首个等于 id 的项：其后元素整体左移一位，计数减一后返回；
 * 未找到则不修改。尾项无需清零，超出 fingerprint_count 的内容无效。不删除模块模板、不保存 Flash。
 */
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

/*
 * 本地指纹录入入口（FP_MENU 按 1）：先检查模块缓存可用、白名单未满且能分配到空闲槽号；
 * 任一失败回 FP_MENU 并显示 FP NOT FOUND / FP FULL（未满但无空闲槽也视为 FP FULL）。
 * 通过则记录本次暂定槽号 s_fp_new_id，进入 FP_ENROLL_FIRST 清提示并刷新活动时间；
 * 此时还没有写入模块或白名单，后续由 PollFingerprint 两次采集成功后统一提交。
 */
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

    s_fp_new_id = id; /* 暂定空闲槽号，尚需两次按压成功后才用于 StoreModel/AddFingerprintId。 */
    s_state = APP_STATE_FP_ENROLL_FIRST;
    s_last_activity_ms = SysTick_GetMs();
    s_notice[0] = '\0';
    s_notice_until = 0;
    s_display_dirty = 1;
}

/*
 * 指纹轮询/录入状态机（每轮主循环调用，常规取图节流到每 150 ms 一次）。
 * AS608 图像与特征缓冲同一时刻只能服务一个流程，因此优先级规则是：
 *   1) 模块缓存不可用：仅清掉遗留的蓝牙 RELEASE 状态，然后返回，不发串口命令。
 *   2) 蓝牙录入刚结束处于 RELEASE：只做“等手指离开”检测；手指仍能取到图像就不恢复本地功能。
 *   3) 蓝牙录入处于 FIRST/SECOND：远程会话独占指纹模块，直接返回，不执行本地解锁或本地录入。
 *   4) 否则按本地状态处理：LOCKED 做 1:N 指纹开锁；FP_ENROLL_FIRST 采集第一枚并生成 Buf1 特征；
 *      FP_ENROLL_SECOND 采集第二枚、Buf2 特征、合并并存储新模板；其他状态不访问指纹。
 * 未检测到手指时 GetImage 返回 0，轮询直接返回等下一周期；不会因无手指产生错误提示。
 */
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

    /* 蓝牙录入结束后的释放等待：只用 GetImage 判断手指是否仍按住，不匹配也不存储。 */
    if (s_bt_fp_state == APP_BT_FP_RELEASE)
    {
        if ((uint32_t)(now - s_last_fp_ms) < APP_FP_PERIOD_MS)
        {
            return;
        }
        s_last_fp_ms = now;
        if (BspAs608_GetImage() == 0U)
        {
            /* 取图失败（通常表示手指已移开）才清 RELEASE 回 NONE；成功反而保留状态继续等待。 */
            App_BtFpClear();
        }
        return;
    }

    /* 蓝牙采集第一步/第二步尚未结束：暂停所有本地指纹操作，等远端 CAPTURE/CANCEL/超时收尾。 */
    if (s_bt_fp_state != APP_BT_FP_NONE)
    {
        return;
    }

    if ((uint32_t)(now - s_last_fp_ms) < APP_FP_PERIOD_MS)
    {
        return;
    }

    s_last_fp_ms = now; /* 以下本地取图流程本次获得指纹模块使用权。 */

    /* 锁定待机：已登记任何指纹时才轮询，做 1:N 搜索并仅凭白名单槽号决定是否开锁。 */
    if (s_state == APP_STATE_LOCKED)
    {
        if (s_config->fingerprint_count == 0U)
        {
            return; /* 白名单为空时完全不操作 AS608，避免无意义的 1:N 搜索。 */
        }

        if (BspAs608_GetImage() == 0U)
        {
            return; /* 无手指或成像失败：等待下个周期，不报错。 */
        }
        App_WakeScreen(); /* 确实采到图像后才点亮屏幕并刷新活动时间。 */
        if (BspAs608_Image2Tz(1U) == 0U)
        {
            return;
        }
        if (BspAs608_Search(&page, &score) == 0U)
        {
            return;
        }

        /* 只有槽号在 MCU 白名单时才开锁；模块里存在但未登记的模板只提示、不计认证失败。 */
        if (App_IsKnownFingerprint(page) != 0U)
        {
            App_Unlock(APP_UNLOCK_FINGERPRINT);
        }
        else
        {
            App_SetNotice("FP UNKNOWN", 1500U);
        }
    }
    /*
     * 本地录入第一枚：把本次图像特征写入模块特征缓冲区 1，成功即进入第二步等待再次按压。
     * 失败（提取特征失败）回 FP_MENU；暂定槽号尚未写入，不产生白名单或固件模板副作用。
     */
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

        /* 第一枚特征已保存在 Buf1；切换提示到 PLACE AGAIN，供用户换角度/位置再次按压。 */
        s_state = APP_STATE_FP_ENROLL_SECOND;
        s_last_activity_ms = now;
        s_display_dirty = 1;
    }
    /*
     * 本地录入第二枚：Buf2 特征 -> RegModel 合并 -> 尝试写入暂定槽号 -> 加入白名单 -> 保存 Flash。
     * 第二枚取图失败不改变状态；特征提取、合并或存储失败回菜单并提示对应错误，尚未加入白名单。
     */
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

        /* 存储前先清空目标槽的旧模板（可能是已被删除但残留的槽）；返回值有意忽略，
         * 模块无旧模板时删除可能失败。若随后 StoreModel 失败，直接回菜单报错，不改白名单。 */
        (void)BspAs608_DeleteModel((uint16_t)s_fp_new_id, 1U);
        if (BspAs608_StoreModel((uint16_t)s_fp_new_id) == 0U)
        {
            s_state = APP_STATE_FP_MENU;
            App_SetNotice("FP STORE ERR", 1500U);
            return;
        }

        /* 模板已写入模块：先追加 RAM 白名单、回菜单并刷新活动时间，再保存。
         * 与蓝牙新增不同，本地路径保存失败不回滚白名单或模块模板，只在 OLED 提示 SAVE FAIL。 */
        App_AddFingerprintId((uint16_t)s_fp_new_id);
        s_state = APP_STATE_FP_MENU;
        s_last_activity_ms = now;
        App_NoticeAfterSave("FP SAVED");
    }
}

/* 蓝牙命令行分隔符：空格或逗号（命令已由 Poll 统一转成大写）；是分隔符返回 1，否则 0。 */
static uint8_t App_BtIsSeparator(char value)
{
    return ((value == ' ') || (value == ',')) ? 1U : 0U;
}

/* 校验 text 恰好 length==6 字节且每个字符都是 ASCII '0'~'9'；空指针/其他长度返回 0，不比较密码内容。 */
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

/*
 * 管理类命令的鉴权+续期门卫：先检查当前会话是否有效（无效时清状态并回 ERR: AUTH、返回 0）；
 * 有效则调用 Touch 把空闲截止时间顺延到 now+30 s 并返回 1。业务分支只在返回 1 后执行。
 */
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

/*
 * 蓝牙 AUTH/OPEN 的密码校验失败统一入口：计入与本地键盘共享的失败次数。
 * 若本次失败刚好触发 LOCKOUT，额外清会话并回 ERR: LOCKOUT；否则回 ERR: PASSWORD。
 * 密码格式不符（非六位数字）也走这里计数，但不会通过校验。
 */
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

/* 蓝牙 CARD LIST 应答：先 "CARDS: n\r\n"，再逐行 "CARD i: UID\r\n"（i 从 1 起，UID 为 8 位大写十六进制）。 */
static void App_BtSendCardList(void)
{
    uint8_t i;
    char uid_text[9];

    App_BtSendTextNumber("CARDS: ", (uint32_t)s_config->card_count, "\r\n");

    for (i = 0; i < s_config->card_count; i++)
    {
        App_UidToText(uid_text, s_config->card_uids[i]);
        App_BtSendTextNumber("CARD ", (uint32_t)(i + 1U), ": ");
        BspHc06_SendString(uid_text);
        BspHc06_SendString("\r\n");
    }
}

/* 蓝牙 FP LIST 应答：先 "FINGERPRINTS: n\r\n"，再逐个发送 "FP id\r\n"；id 是白名单中的模板槽号。 */
static void App_BtSendFingerprintList(void)
{
    uint8_t i;

    App_BtSendTextNumber("FINGERPRINTS: ", (uint32_t)s_config->fingerprint_count, "\r\n");

    for (i = 0; i < s_config->fingerprint_count; i++)
    {
        App_BtSendTextNumber("FP ", (uint32_t)s_config->fingerprint_ids[i], "\r\n");
    }
}

/*
 * 蓝牙 FP ADD 的实现（调用前已通过管理员鉴权）：检查没有其他录入在途（否则 ERR: BUSY）、
 * 模块已握手可用（ERR: FP）、白名单未满且有 0~7 空闲槽（ERR: FP FULL）。
 * 通过则只分配并暂存 s_bt_fp_id，进入 FIRST，打印 "OK: FP START id\r\nFP PLACE 1\r\n"；
 * 此时未采集、未写模块模板、未改白名单、未保存 Flash。
 */
static void App_BtFpStart(void)
{
    uint8_t id;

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

    App_BtSendTextNumber("OK: FP START ", (uint32_t)id, "\r\nFP PLACE 1\r\n");
}

/*
 * 蓝牙 FP CAPTURE 的实现（已鉴权）。只有处于 FIRST 或 SECOND 才能调用，否则 ERR: FP。
 * FIRST：取图并 Image2Tz(1)，成功后进入 SECOND，回 "OK: FP CAPTURED 1\r\nFP PLACE 2\r\n"；
 * SECOND：取图并 Image2Tz(2) -> RegModel 合并 -> 删除目标槽旧模板 -> StoreModel -> 加白名单 -> 保存 Flash。
 * 成功后回 "OK: FP ADDED id\r\n"。取图/特征提取失败停留在当前步骤可重试；合并/存储失败不写白名单，
 * 转入 RELEASE 等待手指离开。保存失败是唯一回滚路径：从 RAM 删除刚追加的 ID，并删除模块中刚存的模板。
 * 进入有效步骤后，无论成功失败，结束时都清暂存槽号并进入 RELEASE，让 PollFingerprint 确认手指离开后恢复本地搜索。
 */
static void App_BtFpCapture(void)
{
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

    /* 模板已成功写入模块后才登记白名单，然后保存；下面的失败分支负责回滚这两步的副作用。 */
    App_AddFingerprintId((uint16_t)s_bt_fp_id);
    if (Storage_Save() == 0U)
    {
        /* Flash 保存失败：撤销刚加入的 RAM 白名单并删除模块模板（忽略删除返回值），保证不留半登记指纹。 */
        App_DeleteFingerprintId((uint16_t)s_bt_fp_id);
        (void)BspAs608_DeleteModel((uint16_t)s_bt_fp_id, 1U);
        s_bt_fp_state = APP_BT_FP_RELEASE;
        s_bt_fp_id = 0U;
        BspHc06_SendString("ERR: SAVE\r\n");
        return;
    }

    /* 成功应答先使用释放前的槽号；随后清暂存并进入释放等待，避免同一手指立刻触发本地开锁。 */
    App_BtSendTextNumber("OK: FP ADDED ", (uint32_t)s_bt_fp_id, "\r\n");

    s_bt_fp_state = APP_BT_FP_RELEASE;
    s_bt_fp_id = 0U;
}

/*
 * 蓝牙 FP CANCEL：若正在第一或第二次采集之间，则放弃流程转入 RELEASE（等待手指离开）并清暂存 ID；
 * 其他状态保持原样（NONE 仍空闲，RELEASE 仍释放等待）。两步采集期间模板尚未写入模块/白名单，无需删除；
 * 无论是否真的处于采集中都回 OK: FP CANCEL。
 */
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

/*
 * 蓝牙管理员命令解析器：处理 PASSWD、CARD、FP 三组受保护命令，输入 line 已大写且以 NUL 结尾。
 * 返回值：1 表示命令属于这三组之一，已经给出成功或错误应答；0 表示完全不认识，交回上层回 ERR COMMAND。
 * 每组都先匹配“组名 + 空格/逗号分隔符”，再调用 RequireAdmin（鉴权失败只回 ERR: AUTH，不再解析子命令）；
 * 鉴权通过后按各自语法检查参数并执行，错误应答含 ERR: FORMAT / MISMATCH / CARD / FP / BUSY / SAVE 等。
 * 所有长度判断都在读取对应字符/使用 strlen 之前完成；line 由行缓冲保证 NUL 结尾。
 */
static uint8_t App_BtHandleAdminCommand(const char *line, uint8_t length, uint32_t now)
{
    const char *argument;
    const char *value;
    const char *new_password;
    uint8_t is_admin;
    uint8_t index;
    uint8_t id;

    /* ---------- 组 1：PASSWD ADMIN <新密码> <确认密码> 或 PASSWD USER <新密码> <确认密码> ---------- */
    /* 线上格式如 "PASSWD ADMIN 222222 222222"（空格也可换成逗号）。"PASSWD" 后必须先有分隔符。 */
    if ((length >= 7U) && (strncmp(line, "PASSWD", 6U) == 0) &&
        (App_BtIsSeparator(line[6]) != 0U))
    {
        if (App_BtRequireAdmin(now) == 0U)
        {
            return 1U;
        }

        argument = &line[7]; /* 跳过 "PASSWD "，指向 ADMIN/USER 角色名。 */

        /* 角色后的分隔符则新密码起点不同：ADMIN 占 5 字符后空一格，new_password 从 +6 开始；
         * USER 占 4 字符，new_password 从 +5 开始。is_admin 决定最终写入哪一组密码。 */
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

        /* 剩余部分必须恰为 "<6位数字><分隔符><6位数字>" 共 13 字符；两次都只接受六位 ASCII 数字。 */
        if ((strlen(new_password) != 13U) ||
            (App_BtIsSeparator(new_password[6]) == 0U) ||
            (App_BtIsSixDigits(new_password, APP_PASSWORD_LENGTH) == 0U) ||
            (App_BtIsSixDigits(&new_password[7], APP_PASSWORD_LENGTH) == 0U))
        {
            BspHc06_SendString("ERR: FORMAT\r\n");
            return 1U;
        }

        /* 两种密码都要求两次输入完全一致，否则拒绝且不动现有配置。 */
        if (memcmp(new_password, &new_password[7], APP_PASSWORD_LENGTH) != 0)
        {
            BspHc06_SendString("ERR: MISMATCH\r\n");
            return 1U;
        }

        /* 校验全部通过后直接覆盖 RAM 中对应 6 字节密码，再经 App_BtSaveReply 尝试保存并回复
         * OK: ADMIN PASSWORD / OK: USER PASSWORD（保存失败统一 ERR: SAVE）。
         * 注意：保存失败不回滚 RAM，新密码当次上电已生效，复位后可能重新读到 Flash 中的旧密码。 */
        if (is_admin != 0U)
        {
            memcpy(s_config->admin_password, new_password, APP_PASSWORD_LENGTH);
            App_BtSaveReply("OK: ADMIN PASSWORD\r\n");
        }
        else
        {
            memcpy(s_config->user_password, new_password, APP_PASSWORD_LENGTH);
            App_BtSaveReply("OK: USER PASSWORD\r\n");
        }

        return 1U;
    }

    /* ---------- 组 2：CARD LIST 查询门卡；CARD DEL <1基序号> 删除已有门卡 ---------- */
    if ((length >= 5U) && (strncmp(line, "CARD", 4U) == 0) &&
        (App_BtIsSeparator(line[4]) != 0U))
    {
        if (App_BtRequireAdmin(now) == 0U)
        {
            return 1U;
        }

        argument = &line[5]; /* 指向 CARD 后的子命令；LIST 必须整串相等，不允许多余字符。 */

        if (strcmp(argument, "LIST") == 0)
        {
            App_BtSendCardList();
        }
        else if ((strncmp(argument, "DEL", 3U) == 0) &&
                 (App_BtIsSeparator(argument[3]) != 0U))
        {
            value = &argument[4]; /* "CARD DEL " 后的序号参数，只允许单个数字字符 '1'~'7'。 */

            if ((strlen(value) == 1U) && (value[0] >= '1') && (value[0] <= '7'))
            {
                index = (uint8_t)(value[0] - '1'); /* 蓝牙展示与本地菜单同为 1 基，数组使用 0 基下标。 */

                if (index < s_config->card_count)
                {
                    /* 删除并立即尝试保存：RemoveCardAt 返回 1 才回 OK: CARD DELETED，否则 ERR: SAVE；
                     * 它已在 RAM 中完成移位删除，保存失败不回滚。序号越界/非法的应答均为 ERR: CARD。 */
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

    /* ---------- 组 3：FP LIST / FP ADD / FP CAPTURE / FP CANCEL / FP DEL <0基ID> ---------- */
    if ((length >= 3U) && (strncmp(line, "FP", 2U) == 0) &&
        (App_BtIsSeparator(line[2]) != 0U))
    {
        if (App_BtRequireAdmin(now) == 0U)
        {
            return 1U;
        }

        argument = &line[3]; /* 指向 FP 后的子命令；精确匹配 LIST/ADD/CAPTURE/CANCEL/DEL 前缀。 */

        if (strcmp(argument, "LIST") == 0)
        {
            App_BtSendFingerprintList();
        }
        /* ADD 建立录入上下文；CAPTURE 推进一步；CANCEL 放弃未完成录入。三者各自负责应答文本。 */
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
            /* 正在录入/释放等待时禁止删除，避免删掉本次占用或刚写入的模板。 */
            if (s_bt_fp_state != APP_BT_FP_NONE)
            {
                BspHc06_SendString("ERR: BUSY\r\n");
                return 1U;
            }

            value = &argument[4]; /* "FP DEL " 后单个字符，直接是白名单/模块槽号 0~7，不是 1 基序号。 */

            if ((strlen(value) == 1U) && (value[0] >= '0') && (value[0] <= '7'))
            {
                id = (uint8_t)(value[0] - '0');

                /* 三重前置条件按短路顺序检查：ID 未登记、模块不可用、模块删除失败均回 ERR: FP，
                 * 此时不改 RAM 白名单、不保存。只有三项全过才从 RAM 移除该 ID 并尝试保存。
                 * 与蓝牙新增的失败回滚不同：若此处保存失败，模块模板已删且 RAM 白名单已移除，不会恢复；
                 * 若复位后 Flash 仍保留旧白名单，该槽已被删除，后续搜索也不会命中。 */
                if ((App_IsKnownFingerprint((uint16_t)id) == 0U) ||
                    (BspAs608_IsAvailable() == 0U) ||
                    (BspAs608_DeleteModel((uint16_t)id, 1U) == 0U))
                {
                    BspHc06_SendString("ERR: FP\r\n");
                }
                else
                {
                    App_DeleteFingerprintId((uint16_t)id);
                    App_BtSaveReply("OK: FP DELETED\r\n");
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

    return 0U; /* 不属于 PASSWD/CARD/FP 管理命令：未发送任何应答，交回 App_BtProcessLine。 */
}

/*
 * 蓝牙 ASCII 行命令分发。line 已经过 App_BtPoll 去换行、转大写并以 NUL 结尾且非空。
 * 无会话即可使用的公共命令：
 *   STATUS                              查询门锁状态，只报告 LOCKED/UNLOCKED/LOCKOUT，其余为 BUSY；
 *   LOCK                                仅在 UNLOCKED 时上锁，重复锁定幂等；
 *   LOGOUT                              撤销管理员会话/未完成录入，总回 OK: LOGOUT；
 *   AUTH <6位管理员密码>                在 LOCKED 下建立 30 s 空闲管理员会话，不开锁、不进本地菜单；
 *   OPEN <6位管理员或普通用户密码>      在 LOCKED 下直接开锁，不接受虚位密码/非六位输入。
 * 受保护命令（PASSWD/CARD/FP）由 App_BtHandleAdminCommand 处理；未知命令回 ERR: COMMAND。
 * AUTH/OPEN 的密码错误与格式错误共用计数并可能触发全局锁定；每个分支同步写出完整应答行。
 */
static void App_BtProcessLine(const char *line)
{
    const char *password;
    uint8_t length;
    uint32_t now;

    length = (uint8_t)strlen(line); /* 行最长 39 字符，转 uint8_t 安全。 */
    now = SysTick_GetMs();          /* 本行处理统一使用同一时刻；保存/发送耗时不会改变本次判断基准。 */

    /* STATUS 不需要鉴权，也不续管理员会话；菜单、录入、提示等任何中间状态都映射为 BUSY。 */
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

    /*
     * LOCK 不需要密码或管理员会话：只有当前确实 UNLOCKED 才释放继电器并提示 BT LOCK，回 OK: LOCKED；
     * 已 LOCKED 时重复请求只回 STATE: LOCKED；菜单/认证/指纹录入等中间状态回 STATE: BUSY 且不上锁。
     */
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

    /* LOGOUT 无条件清管理员会话及未完成指纹录入并确认；没有有效会话时也可安全调用。 */
    if (strcmp(line, "LOGOUT") == 0)
    {
        App_BtAdminInvalidate();
        BspHc06_SendString("OK: LOGOUT\r\n");
        return;
    }

    /*
     * AUTH <管理员密码>：只在本地 LOCKED 且密码为严格 6 位 ASCII 数字并与管理员密码相等时成功。
     * 成功清零共享失败计数、启动/续期 30 s 会话并回 OK: ADMIN；此操作不吸合继电器、不改变本地页面。
     * 非 LOCKED（含 UNLOCKED/LOCKOUT/菜单）回 ERR: BUSY；其他任何失败（含普通用户密码、长度错误）
     * 均经 BtPasswordFailure 计一次失败并回 ERR: PASSWORD 或达到阈值时 ERR: LOCKOUT。
     */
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
            s_fail_count = 0;     /* 管理员认证成功同样清零全局连续失败计数。 */
            App_BtAdminTouch(now); /* 成功 AUTH 建立新会话并把截止时间设为 now+30 s；本身不续旧会话以外状态。 */
            BspHc06_SendString("OK: ADMIN\r\n");
        }
        else
        {
            App_BtPasswordFailure(now);
        }
        return;
    }

    /*
     * OPEN <开锁密码>：只接受恰好 6 位 ASCII 数字，且等于管理员或普通用户任一组密码（不做 Contains 虚位匹配）。
     * 仅 LOCKED 时校验：成功调用 App_Unlock(APP_UNLOCK_BLUETOOTH) 并回 OK: UNLOCKED，撤销管理员会话；
     * 已 UNLOCKED 时不再校验密码，直接回 STATE: UNLOCKED；中间状态/锁定倒计时期间回 ERR: BUSY。
     * 在 LOCKED 下输错或格式不符经 BtPasswordFailure 计入共享失败次数，并回 ERR: PASSWORD/ERR: LOCKOUT。
     */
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

    /* 公共/开锁命令均不匹配时，尝试受保护的 PASSWD/CARD/FP；已识别（含被拒绝）则它已发送应答。 */
    if (App_BtHandleAdminCommand(line, length, now) != 0U)
    {
        return;
    }

    /* 所有已知命令组都不匹配：仅回传通用错误，不改变任何状态。 */
    BspHc06_SendString("ERR: COMMAND\r\n");
}

/*
 * 蓝牙接收轮询：每轮先检查管理员会话是否已超时（即使没有新数据也会让会话失效并清除未完成录入），
 * 再排空 USART3 接收队列，逐字节组装成一行一条命令。
 * 规范化：小写 a~z 逐字节转大写；CR 或 LF 都作为行结束符（所以 CRLF 的第二个终止符只看到空行）。
 * 行缓冲最多存 39 字节；若未遇换行就写满，则置 discard 丢弃这一行余下所有字节，直到行结束才恢复接收，
 * 不执行被截断的命令。空行忽略；完整非空行补 NUL 后交 App_BtProcessLine 同步处理和应答。
 */
static void App_BtPoll(void)
{
    uint8_t data;
    uint32_t now;

    /* 空闲计时从最后一次鉴权/续期起算；显式检查使超时在无命令到达时也立即生效。 */
    now = SysTick_GetMs();
    if (s_bt_admin_active != 0U)
    {
        (void)App_BtAdminIsValid(now);
    }

    while (BspHc06_ReadByte(&data) != 0U)
    {
        /* ASCII 小写转大写，让命令与参数角色名大小写不敏感；数字、符号原样保留。 */
        if ((data >= (uint8_t)'a') && (data <= (uint8_t)'z'))
        {
            data = (uint8_t)(data - 32U);
        }

        /* CR、LF 均作为行边界；二者连用（\r\n）时第二个字符遇到空缓冲，不会产生空命令。 */
        if ((data == (uint8_t)'\r') || (data == (uint8_t)'\n'))
        {
            /* 若本行已因超长被标记丢弃，只在行尾清标记/长度并跳过处理；否则处理非空完整行。 */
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
            /* 预留 1 字节给结尾 NUL：39 字符以内正常存入；第 40 个非换行字符触发整行丢弃。 */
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

/* 按当前输入长度生成掩码串：每位数字替换成一个 '*'，末尾补 NUL；调用方保证 text 至少 17 字节。 */
static void App_MakeMask(char *text)
{
    uint8_t i;

    for (i = 0; i < s_input_len; i++)
    {
        text[i] = '*';
    }
    text[s_input_len] = '\0';
}

/*
 * 把 4 字节 UID 转成 8 个字符的大写十六进制文本并补 NUL（text 至少 9 字节）。
 * 显示顺序与 UID 数组一致：uid[0] 的高半字节在最前，不是按 MCU 小端整数格式化。
 */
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

/*
 * 无符号 32 位整数转十进制 ASCII（0~4294967295，最多 10 位）并补 NUL；调用方 text 至少 11 字节。
 * 注意本函数没有缓冲区容量参数，内部 temp[11] 仅用于倒序收集数字，不能直接对外输出超过上限。
 */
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

/* 输入页版式：页 0 顶部标识、页 2 标题、页 4 星号掩码、页 6 按键帮助；只写本地显存。 */
static void App_DrawInputScreen(const char *top, const char *title,
                                const char *mask, const char *help)
{
    BspOled_ShowString(0, 0, top);
    BspOled_ShowString(0, 2, title);
    BspOled_ShowString(0, 4, mask);
    BspOled_ShowString(0, 6, help);
}

/*
 * 按当前 s_state 重画整个界面：先清空 RAM 显存，再按固定版式写入各页字符串，最后一次性 Refresh。
 * 仅在屏幕已点亮且 s_display_dirty 非零时由 App_Loop 调用；输入内容只显示为星号，不显示明文。
 * 解锁页和锁定页的倒计时由软件用当前时刻计算；临界时刻按向上取整显示整秒数。
 * 页 7 通常放按键帮助或短暂提示（CARD_DELETE 满卡时第 7 张卡也占该页）；LOCKOUT 与 CARD_DELETE 不叠加 notice，
 * 避免遮挡倒计时/列表。
 * 本函数不修改业务状态/计时器，只读状态并输出到 OLED；所有界面文案也是主机快照测试的断言目标。
 */
static void App_Render(void)
{
    char line[24]; /* 拼接态文本的临时行缓冲：如 "AUTO LOCK 5s"、"USED: 0 3 5"、UID 列表项。 */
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
    BspOled_Clear(); /* 从空白显存开始整帧重画，未写入的区域保持熄灭。 */

    /* 各状态渲染到页 0~7；页号每页高 8 像素，并非字符行号（有些页面留空作行距）。 */
    switch (s_state)
    {
        case APP_STATE_LOCKED:
            BspOled_ShowString(0, 0, "SMART LOCK");
            BspOled_ShowString(0, 2, "LOCKED");
            BspOled_ShowString(0, 4, "ENTER CODE");
            BspOled_ShowString(0, 6, "A: MENU");
            break;

        case APP_STATE_PASSWORD:
        case APP_STATE_ADMIN_AUTH:
            App_MakeMask(mask);
            App_DrawInputScreen("SMART LOCK",
                                (s_state == APP_STATE_PASSWORD) ? "PASSWORD" : "ADMIN PASSWORD",
                                mask, "#=OK *=CLR B=BACK");
            break;

        /* 开锁页：显示开锁来源标签、自动回锁剩余秒数及手动上锁提示。 */
        case APP_STATE_UNLOCKED:
            BspOled_ShowString(0, 0, "SMART LOCK");
            BspOled_ShowString(0, 2, "UNLOCKED");
            BspOled_ShowString(0, 3, s_unlock_sources[s_unlock_source].label);

            /* 配置值单位秒，先换算为毫秒；elapsed 为无符号经过时间，可跨 SysTick 回绕。 */
            auto_ms = (uint32_t)s_config->auto_lock_seconds * 1000U;
            elapsed = now - s_unlock_ms;
            if (elapsed >= auto_ms)
            {
                remaining = 0U; /* 已到/超过回锁时刻；真正的关锁由主循环处理，显示先按 0 秒。 */
            }
            else
            {
                /* 剩余毫秒向上取整成秒：+999 后整除 1000，因此仍有任意零头也显示为 1 秒。 */
                remaining = ((auto_ms - elapsed) + 999U) / 1000U;
            }
            App_UintToText(remaining, number);
            strcpy(line, "AUTO LOCK "); /* line[24] 足够容纳该前缀、最多秒数文本与 "s"。 */
            strcat(line, number);
            strcat(line, "s");
            BspOled_ShowString(0, 5, line);
            BspOled_ShowString(0, 7, "#: LOCK");
            break;

        /* 主菜单静态布局；每行前的数字就是管理键，页间隔用于留出空隙。 */
        case APP_STATE_MENU:
            BspOled_ShowString(0, 0, "MENU");
            BspOled_ShowString(0, 1, "1 ADMIN PWD");
            BspOled_ShowString(0, 2, "2 USER PWD");
            BspOled_ShowString(0, 3, "3 ADD CARD");
            BspOled_ShowString(0, 4, "4 DEL CARD");
            BspOled_ShowString(0, 5, "5 FP MENU");
            BspOled_ShowString(0, 6, "6 EXIT");
            break;

        /*
         * 新密码设置共用输入页：依据状态和 s_password_target 选择“管理员/普通用户”的新建或确认标题；
         * 输入仍只显示星号，页 6 的帮助不含 '*'（该页只说明 # 确认、B 返回）。
         */
        case APP_STATE_PASSWORD_NEW:
        case APP_STATE_PASSWORD_CONFIRM:
            App_MakeMask(mask);
            App_DrawInputScreen("SETTINGS",
                                ((s_state == APP_STATE_PASSWORD_NEW)
                                     ? ((s_password_target == 0U) ? "NEW ADMIN PWD" : "NEW USER PWD")
                                     : ((s_password_target == 0U) ? "CONFIRM ADMIN" : "CONFIRM USER")),
                                mask, "#=OK B=BACK");
            break;

        /* 新增门卡：仍被要求忽略当前卡（ignore!=0，通常卡还在感应区）时提示先 REMOVE，否则提示 SWIPE。 */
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
                /* 第 i 张卡（0 基）显示在页 i+1，行首显示 1 基序号 "1:"~"7:"。
                 * 构造 "n: XXXXXXXX\0"（12 字节）放进 line[24]；最多 7 张占页 1~7。
                 * 随后的 ShowString(...,"") 不写任何像素；页 7 已在函数开头清空，若有第 7 张卡则保留其内容。 */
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
                /* 在页 2 列出已占用槽号供按键删除：格式 "USED:<空格><id>..."。
                 * 最多 8 个 ID（每个 0~7 一位十进制），连同前缀和 8 个空格共 21 字符，可放入 line[24]。 */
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
            /* 到截止时间的剩余毫秒向上取整为秒，显示在页 4："WAIT ns"。 */
            remaining = ((s_lockout_until - now) + 999U) / 1000U;
            App_UintToText(remaining, number);
            strcpy(line, "WAIT ");
            strcat(line, number);
            strcat(line, "s");
            BspOled_ShowString(0, 4, line);
            break;
    }

    /* 底行短暂提示：仅当非空且当前页未被倒计时/卡片列表占用时叠加到页 7。
     * 提示的到期清除由 App_Loop 负责，这里只根据内容是否非空决定是否绘制。 */
    if ((s_state != APP_STATE_LOCKOUT) &&
        (s_state != APP_STATE_CARD_DELETE) &&
        (s_notice[0] != '\0'))
    {
        BspOled_ShowString(0, 7, s_notice);
    }

    BspOled_Refresh(); /* 整帧写入完成后才推送到面板，避免刷新过程中出现半帧。 */
}

/*
 * 应用上电初始化（main 调用一次，须在驱动和 Storage_Init 之后）。硬件初始化不在本函数内，
 * 但这里负责把全部业务静态状态重新置为确定值：锁定、无失败计数、无蓝牙会话/行残留、
 * 无提示、屏幕开启并待刷新。随后强制释放继电器、点亮/清屏并显示 500 ms 启动画面，
 * 再释放一次继电器并标脏，进入主循环后重画为正式锁定页。阻塞延时期间尚未开始响应输入。
 */
void App_Init(void)
{
    /* 配置来自 Storage 的 RAM 镜像；这里不复制，业务直接在该副本上增删并显式保存。 */
    s_config = Storage_Get();

    /* 本地状态复位：锁定待机、空输入、零失败计数、默认开锁来源。 */
    s_state = APP_STATE_LOCKED;
    s_input_len = 0;
    s_input[0] = '\0';
    s_fail_count = 0;
    s_unlock_source = APP_UNLOCK_PASSWORD;

    /* 读卡去抖复位为“在场且忽略”，上电时贴在感应区的卡不会被立即当成一次刷卡事件。 */
    s_card_present = 1U;
    s_card_ignore = 1U;
    s_card_misses = 0U;

    /* 本地录入暂存与各轮询节拍/活动时间基准；所有毫秒基准对齐到本次初始化附近。 */
    s_fp_new_id = 0U;
    s_last_fp_ms = SysTick_GetMs();
    s_last_key_ms = SysTick_GetMs();
    s_last_card_ms = SysTick_GetMs();
    s_last_activity_ms = SysTick_GetMs();
    s_unlock_ms = SysTick_GetMs();
    s_lockout_until = 0;

    /* 蓝牙接收/管理员会话/远程录入状态全部清零，不继承复位前或上电噪声。 */
    s_bt_line_len = 0U;
    s_bt_discard = 0U;
    s_bt_admin_active = 0U;
    s_bt_admin_until = 0U;
    s_bt_fp_state = APP_BT_FP_NONE;
    s_bt_fp_id = 0U;

    /* OLED 状态：进入前台可见并标记需要绘制正式界面；清掉旧提示与倒计时缓存。 */
    s_screen_on = 1U;
    s_display_dirty = 1U;
    s_notice[0] = '\0';
    s_notice_until = 0;
    s_countdown_last = 0xFFU;

    /* 先确保继电器断开，再点亮 OLED；驱动层已初始化，可直接调用。 */
    BspRelay_Set(0);
    BspOled_DisplayOn();

    SysUart_SendString(&SysUart1, "\r\nSmartDoorLock firmware ready\r\n");

    /* 启动画面直接写入显存并立即刷新，只显示约 500 ms；不是主循环的常驻页面。 */
    BspOled_Clear();
    BspOled_ShowString(0, 0, "SMART LOCK");
    BspOled_ShowString(0, 2, "BASE FIRMWARE");
    BspOled_ShowString(0, 4, "STARTING...");
    BspOled_Refresh();

    SysTick_DelayMs(500U); /* 上电自检展示延时，期间 SysTick 中断仍在计时。 */

    BspRelay_Set(0);       /* 展示后再次确保门锁释放；随后交给主循环接管。 */
    s_display_dirty = 1;   /* 首轮 App_Loop 会重画为锁定待机页。 */
}

/*
 * 主循环的一次迭代（裸机前后台）：不阻塞等待输入，所有耗时由各驱动的轮询/协议超时决定。
 * 顺序：清理过期提示 -> 限频键盘扫描 -> 门卡/指纹/蓝牙轮询 -> 自动回锁或解除锁定或输入超时
 * -> 锁定待机熄屏 -> 按需整屏渲染 -> 完全空闲时 WFI。事件可在轮询中改变状态和计时基准，
 * 所以涉及 elapsed 计算前会重新采样 now；只有真的执行了休眠指令才省电，中断后继续下轮。
 */
void App_Loop(void)
{
    uint32_t now;
    uint8_t key;
    uint32_t auto_ms;
    uint32_t elapsed;
    uint32_t remaining;

    now = SysTick_GetMs(); /* 本轮首个时间基准；仅用于本轮到期的提示、键盘节拍和传入轮询函数。 */

    /* 提示到期：清空字符串并标脏，使底行提示消失；未到期则保留到下次渲染。 */
    if ((s_notice[0] != '\0') && ((int32_t)(now - s_notice_until) >= 0))
    {
        s_notice[0] = '\0';
        s_notice_until = 0;
        s_display_dirty = 1;
    }

    /* 约每 10 ms 扫描一次矩阵键盘；无新键事件返回 0，不改变活动/状态。 */
    if ((uint32_t)(now - s_last_key_ms) >= APP_KEY_PERIOD_MS)
    {
        s_last_key_ms = now;
        key = BspKeypad_Scan();
        if (key != 0U)
        {
            App_HandleKey(key, now);
        }
    }

    /* 三类异步输入依次轮询：RC522 约 100 ms、AS608 约 150 ms；蓝牙每次排空接收队列。 */
    App_PollCard(now);
    App_PollFingerprint(now);
    App_BtPoll();

    /* The poll handlers may update s_unlock_ms or s_last_activity_ms with a
       timestamp later than the one captured at the start of this loop.
       Refresh now before any unsigned elapsed-time comparison. */
    now = SysTick_GetMs();

    /* 解锁态维护自动回锁：到期继电器释放并提示 LOCKED，否则仅更新显示的剩余秒数。 */
    if (s_state == APP_STATE_UNLOCKED)
    {
        auto_ms = (uint32_t)s_config->auto_lock_seconds * 1000U;
        elapsed = now - s_unlock_ms;

        if (elapsed >= auto_ms)
        {
            /* 到期：释放锁、回 LOCKED，并刷新提示/计时；App_SetNotice 会更新活动时间。 */
            App_Lock();
            App_SetNotice("LOCKED", 1000U);
        }
        else
        {
            /* 尚未到期：显示向上取整的剩余秒数；只有整秒值变化时才标脏重画。 */
            remaining = ((auto_ms - elapsed) + 999U) / 1000U;
            App_UpdateCountdown(remaining);
        }
    }
    /* 失败锁定期：到期即清零失败计数并回待机显示 READY；未到期只更新倒计时显示。 */
    else if (s_state == APP_STATE_LOCKOUT)
    {
        if ((int32_t)(now - s_lockout_until) >= 0)
        {
            /* 用有符号差值判断绝对截止时间；到期恢复全部输入，失败计数从 0 重新开始。 */
            s_fail_count = 0;
            s_state = APP_STATE_LOCKED;
            s_display_dirty = 1;
            App_SetNotice("READY", 1500U);
        }
        else
        {
            remaining = ((s_lockout_until - now) + 999U) / 1000U;
            App_UpdateCountdown(remaining);
        }
    }
    /*
     * 其余非锁定态（密码/管理员认证、菜单、改密、增删卡、指纹录入等）超过 30 s 无活动：
     * 放弃当前交互并用 TIMEOUT 提示回待机。UNLOCKED 已由上一分支自动回锁，LOCKOUT 不在此处理。
     */
    else if (s_state != APP_STATE_LOCKED)
    {
        if ((uint32_t)(now - s_last_activity_ms) >= APP_INPUT_TIMEOUT_MS)
        {
            App_SetState(APP_STATE_LOCKED);
            App_SetNotice("TIMEOUT", 1500U);
        }
    }

    /* The auto-lock/lockout/input-timeout handlers above can set a notice and
       update s_last_activity_ms. Refresh again before the screen-sleep test so
       a newer timestamp never causes an unsigned underflow. */
    now = SysTick_GetMs();

    /* 省电熄屏只针对锁定待机：30 s 无交互才发 DisplayOff；其他状态到期先回锁定，另计熄屏时间。 */
    if ((s_state == APP_STATE_LOCKED) && (s_screen_on != 0U) &&
        ((uint32_t)(now - s_last_activity_ms) >= APP_SCREEN_TIMEOUT_MS))
    {
        App_SleepScreen();
    }

    /* 只有屏幕开启且内容有变化时才重画；完成后清 dirty，熄屏期间不消费绘制请求。 */
    if ((s_display_dirty != 0U) && (s_screen_on != 0U))
    {
        App_Render();
        s_display_dirty = 0U;
    }

    /* 已熄屏且没有待绘制内容：执行 WFI 进入低功耗等待，任何已使能中断（含 1 ms SysTick）都可唤醒。
     * 若屏幕仍亮或还有待刷新界面则不进入 WFI，立即返回 main 的 while(1) 开始下一轮轮询。 */
    if ((s_screen_on == 0U) && (s_display_dirty == 0U))
    {
        __WFI();
    }
}

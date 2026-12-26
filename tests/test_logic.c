/*
 * tests/test_logic.c - 纯逻辑模块主机测试（不依赖 STM32 或驱动）
 * 覆盖 Password_MatchExact 的长度/空指针边界、Password_Contains 的虚位窗口位置、
 * Password_MatchesAny 的双密码选择，以及 Crc16_Calc 的标准向量与空输入。
 * 用普通 GCC 编译运行，失败只累计并在结尾返回非 0，由 CI 判定。
 */
#include <stdint.h>
#include <stdio.h>
#include "password.h"
#include "crc.h"

/* 全局计数：每条 check 调用算一个断言用例，main 末尾输出汇总。 */
static int g_tests_run = 0;
static int g_tests_failed = 0;

/* 通用断言辅助：打印 PASS/FAIL 与用例名，并更新全局运行/失败计数（不提前中止）。 */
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

int main(void)
{
    /* 测试向量：两组固定 6 位密码，以及 16 位输入中把管理员密码放在末尾的虚位输入。 */
    const uint8_t *admin = (const uint8_t *)"123456";
    const uint8_t *user = (const uint8_t *)"654321";
    const uint8_t *admin_in_16 = (const uint8_t *)"0000000000123456";

    /* 精确匹配：正确密码、错误内容、5/7 字节长度与 NULL 都必须按精确规则拒绝。 */
    check("exact match admin",
          Password_MatchExact((const uint8_t *)"123456", 6U, admin) == 1U);
    check("exact match user",
          Password_MatchExact((const uint8_t *)"654321", 6U, user) == 1U);
    check("exact mismatch",
          Password_MatchExact((const uint8_t *)"123457", 6U, admin) == 0U);
    check("exact short input rejected",
          Password_MatchExact((const uint8_t *)"12345", 5U, admin) == 0U);
    check("exact long input rejected",
          Password_MatchExact((const uint8_t *)"1234560", 7U, admin) == 0U);
    check("exact null input rejected",
          Password_MatchExact(0, 6U, admin) == 0U);

    /* 虚位密码：6 位真实密码位于整串开头、末尾、中间或 16 字节最大输入末尾都应命中。 */
    check("virtual password at beginning",
          Password_Contains((const uint8_t *)"123456", 6U, admin) == 1U);
    check("virtual password at end",
          Password_Contains((const uint8_t *)"000123456", 9U, admin) == 1U);
    check("virtual password in middle",
          Password_Contains((const uint8_t *)"9912345622", 10U, admin) == 1U);
    check("virtual password at maximum length",
          Password_Contains(admin_in_16, 16U, admin) == 1U);
    /* 窗口边界：短于 6 字节、完全不符、另一组密码、全输入无此窗口都应拒绝。 */
    check("virtual password too short",
          Password_Contains((const uint8_t *)"12345", 5U, admin) == 0U);
    check("virtual password mismatch",
          Password_Contains((const uint8_t *)"123457", 6U, admin) == 0U);
    check("virtual password second value",
          Password_Contains((const uint8_t *)"000654321111", 12U, user) == 1U);
    check("virtual password absent",
          Password_Contains((const uint8_t *)"0000000000000000", 16U, admin) == 0U);

    /* 双密码入口：管理员、普通用户、任一虚位形式命中；两个窗口都不存在才返回 0。 */
    check("matches any admin",
          Password_MatchesAny((const uint8_t *)"123456", 6U, admin, user) == 1U);
    check("matches any user",
          Password_MatchesAny((const uint8_t *)"654321", 6U, admin, user) == 1U);
    check("matches any virtual",
          Password_MatchesAny((const uint8_t *)"0012345600", 10U, admin, user) == 1U);
    check("matches any wrong",
          Password_MatchesAny((const uint8_t *)"000000", 6U, admin, user) == 0U);

    /* CRC 标准校验：ASCII "123456789" 的 CCITT-FALSE 结果为 0x29B1；空输入返回初值 0xFFFF。 */
    check("CRC16 CCITT-FALSE standard vector",
          Crc16_Calc((const uint8_t *)"123456789", 9U) == 0x29B1U);
    check("CRC16 empty input",
          Crc16_Calc(0, 0U) == 0xFFFFU);

    /* 汇总并按是否有失败决定进程退出码。 */
    printf("\n%d tests run, %d failed.\n", g_tests_run, g_tests_failed);

    return (g_tests_failed == 0) ? 0 : 1;
}

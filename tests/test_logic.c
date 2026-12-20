#include <stdint.h>
#include <stdio.h>
#include "password.h"
#include "crc.h"

static int g_tests_run = 0;
static int g_tests_failed = 0;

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
    const uint8_t *admin = (const uint8_t *)"123456";
    const uint8_t *user = (const uint8_t *)"654321";
    const uint8_t *admin_in_16 = (const uint8_t *)"0000000000123456";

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

    check("virtual password at beginning",
          Password_Contains((const uint8_t *)"123456", 6U, admin) == 1U);
    check("virtual password at end",
          Password_Contains((const uint8_t *)"000123456", 9U, admin) == 1U);
    check("virtual password in middle",
          Password_Contains((const uint8_t *)"9912345622", 10U, admin) == 1U);
    check("virtual password at maximum length",
          Password_Contains(admin_in_16, 16U, admin) == 1U);
    check("virtual password too short",
          Password_Contains((const uint8_t *)"12345", 5U, admin) == 0U);
    check("virtual password mismatch",
          Password_Contains((const uint8_t *)"123457", 6U, admin) == 0U);
    check("virtual password second value",
          Password_Contains((const uint8_t *)"000654321111", 12U, user) == 1U);
    check("virtual password absent",
          Password_Contains((const uint8_t *)"0000000000000000", 16U, admin) == 0U);

    check("matches any admin",
          Password_MatchesAny((const uint8_t *)"123456", 6U, admin, user) == 1U);
    check("matches any user",
          Password_MatchesAny((const uint8_t *)"654321", 6U, admin, user) == 1U);
    check("matches any virtual",
          Password_MatchesAny((const uint8_t *)"0012345600", 10U, admin, user) == 1U);
    check("matches any wrong",
          Password_MatchesAny((const uint8_t *)"000000", 6U, admin, user) == 0U);

    check("CRC16 CCITT-FALSE standard vector",
          Crc16_Calc((const uint8_t *)"123456789", 9U) == 0x29B1U);
    check("CRC16 empty input",
          Crc16_Calc(0, 0U) == 0xFFFFU);

    printf("\n%d tests run, %d failed.\n", g_tests_run, g_tests_failed);

    return (g_tests_failed == 0) ? 0 : 1;
}

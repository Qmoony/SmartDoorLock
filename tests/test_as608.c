#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "stm32f10x.h"
#include "sys_tick.h"
#include "sys_uart.h"
#include "bsp_as608.h"

static int g_tests_run = 0;
static int g_tests_failed = 0;

static uint32_t g_now_ms = 0;
static uint8_t g_rx[64];
static uint8_t g_rx_head = 0;
static uint8_t g_rx_tail = 0;
static uint16_t g_search_page = 0;
static uint16_t g_search_score = 0;
static uint8_t g_search_confirm = 0;

SysUart_t SysUart2;

static void check(const char *name, int condition)
{
    g_tests_run++;
    if (condition == 0)
    {
        g_tests_failed++;
        printf("FAIL: %s\n", name);
    }
}

uint32_t SysTick_GetMs(void)
{
    return g_now_ms;
}

void SysTick_DelayMs(uint32_t ms)
{
    g_now_ms += ms;
}

static void queue_response(uint8_t confirmation, const uint8_t *data,
                           uint8_t data_length)
{
    uint8_t frame[32];
    uint16_t checksum = 0;
    uint8_t i;
    uint8_t package_length = (uint8_t)(3U + data_length);

    frame[0] = 0xEFU;
    frame[1] = 0x01U;
    frame[2] = 0xFFU;
    frame[3] = 0xFFU;
    frame[4] = 0xFFU;
    frame[5] = 0xFFU;
    frame[6] = 0x07U;
    frame[7] = 0x00U;
    frame[8] = package_length;
    frame[9] = confirmation;

    for (i = 0; i < data_length; i++)
    {
        frame[10U + i] = data[i];
    }

    for (i = 6U; i < (uint8_t)(10U + data_length); i++)
    {
        checksum = (uint16_t)(checksum + frame[i]);
    }

    frame[10U + data_length] = (uint8_t)((checksum >> 8) & 0xFFU);
    frame[11U + data_length] = (uint8_t)(checksum & 0xFFU);

    for (i = 0; i < (uint8_t)(12U + data_length); i++)
    {
        g_rx[g_rx_tail] = frame[i];
        g_rx_tail++;
    }
}

void SysUart_Flush(SysUart_t *uart)
{
    (void)uart;
    g_rx_head = 0;
    g_rx_tail = 0;
}

void SysUart_SendBuffer(SysUart_t *uart, const uint8_t *data, uint16_t len)
{
    (void)uart;

    if ((len >= 10U) && (data[0] == 0xEFU) && (data[1] == 0x01U))
    {
        if (data[9] == 0x13U)
        {
            queue_response(0x00U, 0, 0);
        }
        else if (data[9] == 0x04U)
        {
            if (g_search_confirm == 0x00U)
            {
                uint8_t search_data[4];
                search_data[0] = (uint8_t)((g_search_page >> 8) & 0xFFU);
                search_data[1] = (uint8_t)(g_search_page & 0xFFU);
                search_data[2] = (uint8_t)((g_search_score >> 8) & 0xFFU);
                search_data[3] = (uint8_t)(g_search_score & 0xFFU);
                queue_response(0x00U, search_data, 4U);
            }
            else
            {
                queue_response(g_search_confirm, 0, 0);
            }
        }
        else
        {
            queue_response(0x00U, 0, 0);
        }
    }
}

uint8_t SysUart_ReadByte(SysUart_t *uart, uint8_t *data)
{
    (void)uart;

    if ((data == 0) || (g_rx_head >= g_rx_tail))
    {
        return 0;
    }

    *data = g_rx[g_rx_head];
    g_rx_head++;
    return 1;
}

static void test_verify_password(void)
{
    g_rx_head = 0;
    g_rx_tail = 0;
    check("AS608 default password verification", BspAs608_Init() == 1U);
}

static void test_search_response(void)
{
    uint16_t page = 0xAAAAU;
    uint16_t score = 0xBBBBU;

    g_rx_head = 0;
    g_rx_tail = 0;
    g_search_page = 0x0002U;
    g_search_score = 0x0045U;
    g_search_confirm = 0x00U;
    check("AS608 search returns match",
          BspAs608_Search(&page, &score) == 1U);
    check("AS608 search page parsed", page == 0x0002U);
    check("AS608 search score parsed", score == 0x0045U);

    page = 0xAAAAU;
    score = 0xBBBBU;
    g_search_confirm = 0x09U;
    check("AS608 search rejects no-match",
          BspAs608_Search(&page, &score) == 0U);
    check("AS608 no-match leaves outputs unchanged",
          (page == 0xAAAAU) && (score == 0xBBBBU));
}

int main(void)
{
    test_verify_password();
    test_search_response();

    printf("test_as608: %d tests run, %d failed.\n",
           g_tests_run, g_tests_failed);
    return (g_tests_failed == 0) ? 0 : 1;
}

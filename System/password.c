/*
 * password.c - 精确密码与虚位密码的纯逻辑实现
 * 不依赖硬件，主机测试与固件共用。密码按固定长度字节数组比较，不按 C 字符串处理，
 * 因此密码中的 '0' 等字符不会被截断；调用方须保证数组长度不少于 PASSWORD_LENGTH。
 */
#include "password.h"
#include <string.h>

/* 精确匹配：长度、空指针和内容三者都满足才通过。 */
uint8_t Password_MatchExact(const uint8_t *input, uint8_t input_length,
                            const uint8_t *password)
{
    /* 只接受恰好 6 字节；短输入或带额外数字的长输入在管理员认证中均拒绝。 */
    if ((input == 0) || (password == 0) || (input_length != PASSWORD_LENGTH))
    {
        return 0;
    }

    return (memcmp(input, password, PASSWORD_LENGTH) == 0) ? 1U : 0U;
}

/*
 * 虚位密码：把输入看成滑动窗口，只要某一个长度为 6 的连续片段等于 password
 * 就算匹配；最长输入由上层限制为 16 字节，i 的范围不会溢出 uint8_t。
 */
uint8_t Password_Contains(const uint8_t *input, uint8_t input_length,
                          const uint8_t *password)
{
    uint8_t i;

    if ((input == 0) || (password == 0) || (input_length < PASSWORD_LENGTH))
    {
        return 0;
    }

    /* 最后一个窗口从 input_length - 6 开始，含起始位置 0。 */
    for (i = 0; i <= (uint8_t)(input_length - PASSWORD_LENGTH); i++)
    {
        if (memcmp(&input[i], password, PASSWORD_LENGTH) == 0)
        {
            return 1;
        }
    }

    return 0;
}

/* 依次尝试两个密码；任一命中立即返回 1，不再检查另一个。 */
uint8_t Password_MatchesAny(const uint8_t *input, uint8_t input_length,
                            const uint8_t *password1, const uint8_t *password2)
{
    if ((Password_Contains(input, input_length, password1) != 0U) ||
        (Password_Contains(input, input_length, password2) != 0U))
    {
        return 1;
    }

    return 0;
}

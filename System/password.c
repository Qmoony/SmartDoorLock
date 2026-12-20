#include "password.h"
#include <string.h>

uint8_t Password_MatchExact(const uint8_t *input, uint8_t input_length,
                            const uint8_t *password)
{
    if ((input == 0) || (password == 0) || (input_length != PASSWORD_LENGTH))
    {
        return 0;
    }

    return (memcmp(input, password, PASSWORD_LENGTH) == 0) ? 1U : 0U;
}

uint8_t Password_Contains(const uint8_t *input, uint8_t input_length,
                          const uint8_t *password)
{
    uint8_t i;

    if ((input == 0) || (password == 0) || (input_length < PASSWORD_LENGTH))
    {
        return 0;
    }

    for (i = 0; i <= (uint8_t)(input_length - PASSWORD_LENGTH); i++)
    {
        if (memcmp(&input[i], password, PASSWORD_LENGTH) == 0)
        {
            return 1;
        }
    }

    return 0;
}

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

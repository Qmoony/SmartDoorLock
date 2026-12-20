#ifndef PASSWORD_H
#define PASSWORD_H

#include <stdint.h>

#define PASSWORD_LENGTH 6U

uint8_t Password_MatchExact(const uint8_t *input, uint8_t input_length,
                            const uint8_t *password);
uint8_t Password_Contains(const uint8_t *input, uint8_t input_length,
                          const uint8_t *password);
uint8_t Password_MatchesAny(const uint8_t *input, uint8_t input_length,
                            const uint8_t *password1, const uint8_t *password2);

#endif /* PASSWORD_H */

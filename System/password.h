/*
 * password.h - 门锁密码匹配规则
 * 密码以 6 个 ASCII 字节保存，不含字符串结尾符。提供两类入口：
 * 管理员认证使用“整串精确匹配”，普通密码/虚位密码使用“任意连续 6 字节匹配”。
 */
#ifndef PASSWORD_H
#define PASSWORD_H

#include <stdint.h>

#define PASSWORD_LENGTH 6U /* 密码和单次比较窗口的长度，单位：字节 */

/*
 * 精确匹配：仅当 input、password 均非空且 input_length 恰为 6 字节，
 * 并且这 6 字节与 password 完全相同时返回 1，否则返回 0。
 */
uint8_t Password_MatchExact(const uint8_t *input, uint8_t input_length,
                            const uint8_t *password);

/*
 * 虚位密码匹配：在 input 的前 input_length 字节中查找任意一个连续的
 * 6 字节窗口是否等于 password。长度小于 6 或指针为空返回 0，找到返回 1。
 * 窗口两侧允许有任意额外数字；它只做包含判断，不要求整串相等。
 */
uint8_t Password_Contains(const uint8_t *input, uint8_t input_length,
                          const uint8_t *password);

/*
 * 两个密码中任意一个满足“包含匹配”即返回 1，否则返回 0。
 * App 的普通开锁入口用此函数同时接受管理员密码与普通用户密码。
 */
uint8_t Password_MatchesAny(const uint8_t *input, uint8_t input_length,
                            const uint8_t *password1, const uint8_t *password2);

#endif /* PASSWORD_H */

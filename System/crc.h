/*
 * crc.h - CRC-16/CCITT-FALSE 校验接口
 * 用于配置数据等内存块的完整性检查：
 * 初始值 0xFFFF，多项式 0x1021，高位先算，无输入/输出反转和终异或。
 */
#ifndef CRC_H
#define CRC_H

#include <stdint.h>

/*
 * 计算 data 起始、length 字节数据的 CRC16。
 * length 为 0 时不访问 data 并返回初值 0xFFFF；length 非 0 时 data 必须有效。
 */
uint16_t Crc16_Calc(const uint8_t *data, uint16_t length);

#endif /* CRC_H */

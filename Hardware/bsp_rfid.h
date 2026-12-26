/*
 * bsp_rfid.h - MFRC522（RC522）非接触读卡接口
 * SPI1 轮询方式寻卡并读取 4 字节 UID；只实现寻卡/防冲突，不读写卡内块。
 * UID 以原始 4 字节返回，是否允许开锁由 App 层白名单决定。
 */
#ifndef BSP_RFID_H
#define BSP_RFID_H

#include <stdint.h>

/* 配置软件 NSS 的 SPI1、硬件复位并初始化 RC522、开启天线；若卡已贴近，稍后仍可被读到。 */
void BspRfid_Init(void);

/*
 * 尝试读取一张卡的 4 字节 UID 到 uid[0..3]。
 * 依次执行 REQA 和防冲突（ANTICOLL），校验 UID 的 BCC 异或字节；
 * 成功返回 1；无卡、通信超时、响应不完整、校验失败或 uid 为 NULL 返回 0。
 */
uint8_t BspRfid_ReadUid(uint8_t uid[4]);

#endif /* BSP_RFID_H */

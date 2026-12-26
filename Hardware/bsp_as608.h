/*
 * bsp_as608.h - AS608 指纹识别模块驱动（USART2，57600 8N1）
 * 指纹模板存储在模块内部，MCU 只按模板槽号（page/ID）录入、搜索、存储和删除。
 * 每个函数返回 1 表示成功、0 表示失败；成功以收到完整应答帧且确认码为 0x00 为准。
 * 模块未响应或密码校验失败时，Init 会探测失败；除 IsAvailable 外的业务函数直接返回 0，不会阻塞等待。
 */
#ifndef BSP_AS608_H
#define BSP_AS608_H

#include <stdint.h>

/*
 * 初始化并探测模块：上电等待 100 ms，随后用默认口令（0x00000000）握手。
 * 结果缓存在 s_available 中；返回 1 可用，0 未通过握手（后续操作全部直接失败）。
 */
uint8_t BspAs608_Init(void);

/* 返回最近一次 BspAs608_Init() 的可用状态：1 可用，0 不可用，不重新探测。 */
uint8_t BspAs608_IsAvailable(void);

/* 采集一次手指图像到模块图像缓冲区；检测到手指且采集成功返回 1。 */
uint8_t BspAs608_GetImage(void);

/*
 * 把当前图像生成特征写入模块的特征缓冲区：buffer=1 为第一特征，buffer=2 为第二特征（用于合成）。
 * 没有先采集到有效图像、缓冲区号不支持或模块返回非零确认码时返回 0。
 */
uint8_t BspAs608_Image2Tz(uint8_t buffer);

/*
 * 在模块模板库中做 1:N 搜索（特征缓冲区 1，从 page 0 起至多 300 枚）。
 * 命中时返回 1，并通过输出参数给出模板槽号和匹配分数；未命中或通信失败返回 0，
 * 此时不修改 *page、*score。page 或 score 为 NULL 直接返回 0。
 */
uint8_t BspAs608_Search(uint16_t *page, uint16_t *score);

/* 合并特征缓冲区 1、2 的特征生成一个模板（不落库）；两次采集非同一手指或失败返回 0。 */
uint8_t BspAs608_RegModel(void);

/* 将已合并的模板存入模块内部指定槽号 page（使用特征缓冲区 1 的模板）；成功返回 1。 */
uint8_t BspAs608_StoreModel(uint16_t page);

/* 删除模块内从 page 开始、连续 count 个模板槽；仅修改模块模板库，不改 MCU 白名单。 */
uint8_t BspAs608_DeleteModel(uint16_t page, uint16_t count);

#endif /* BSP_AS608_H */

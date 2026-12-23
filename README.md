# SmartDoorLock 智能门锁

> 写给第一次接触项目的读者：先看懂，再动手。硬件 STM32F103C8T6 最小系统板，Keil MDK + STM32F10x 标准外设库，裸机 C、无 RTOS。文档核对于 2026-12-23；固件以源码为准，实测见 [docs/test_checklist.md](docs/test_checklist.md)。

## 目录索引

不必通读。按目的选一条路线，点击小节即可跳转。

**路线一：想先了解这个项目**
- 项目与现状：[1.1 它是什么](#s1-1) · [1.2 已实现功能](#s1-2) · [1.3 工程现状](#s1-3)
- 工作方式：[3.1 硬件总览](#s3-1) · [3.3 一次开锁到底发生了什么](#s3-3) · [3.5 熄屏、休眠与“锁没锁”的区别](#s3-5)
- 边界与参与：[12.1 已知限制](#s12-1) · [参与改进与持续更新](#contribute)

**路线二：想读懂代码、学习嵌入式开发**
- 预备与原理：[1.2 已实现功能](#s1-2) · [2.1 需要哪些基础](#s2-1) · [2.2 术语速查](#s2-2) · [3.2 软件分层与主循环](#s3-2) · [3.3 一次开锁到底发生了什么](#s3-3) · [3.4 配置和指纹模板存在哪里](#s3-4) · [3.5 熄屏、休眠与“锁没锁”的区别](#s3-5)
- 动手验证：[6.2 在 PC 上运行主机测试](#s6-2)（无需开发板）
- 源码路线与经验：[10.1 分七步阅读](#s10-1) · [10.2 三个真实踩坑](#s10-2) · [10.3 给自学者的建议](#s10-3) · 选读：[8.3 蓝牙会话与安全规则](#s8-3)

**路线三：想亲手复刻一台**
- 准备：[2.3 安全底线](#s2-3) · [12.1 已知限制](#s12-1) · [4.1 物料清单](#s4-1) · [4.2 软件与工具链](#s4-2) · [4.3 替代器件核对](#s4-3)
- 接线：[5.1 两个供电域](#s5-1) · [5.2 逻辑侧引脚总表](#s5-2) · [5.3 12V 电磁锁低边接法](#s5-3) · [5.4 上电前检查](#s5-4)
- 编译与自测：[6.1 Keil 编译烧录](#s6-1) · [6.2 主机测试](#s6-2)
- 本地功能：[7.1 第一次上电](#s7-1) · [7.2 键盘、密码与锁定](#s7-2) · [7.3 管理员菜单](#s7-3) · [7.4 门卡、指纹开锁与回锁熄屏](#s7-4)
- 蓝牙远程（可选）：[8.1 模块身份](#s8-1) · [8.2 手机连接与协议](#s8-2) · [8.3 会话与安全规则](#s8-3) · [8.4 基础命令](#s8-4) · [8.5 管理员命令](#s8-5) · [8.6 远程录入指纹](#s8-6) · [8.7 错误码](#s8-7)
- 验收与资料：[9 复刻验收清单](#s9) · [11 常见问题排查](#s11) · [13 目录与文档索引](#s13)

---

## 1. 认识 SmartDoorLock <a id="s1"></a>

### 1.1 它是什么 <a id="s1-1"></a>

SmartDoorLock 是一台用 STM32 制作的电子门锁控制器：键盘、门卡、指纹或手机蓝牙提供凭证，程序验证通过后让继电器 CH1 吸合，接通 12V 电磁锁使锁舌缩回；默认 5 秒后断电，弹簧使锁舌弹出上锁。它是覆盖“输入 → 验证 → 显示 → 存储 → 执行 → 远程管理”的嵌入式课程设计，适合学习真实项目，并非商用安防产品。

### 1.2 已经实现的功能 <a id="s1-2"></a>

| 方面 | 已实现能力 |
|---|---|
| 密码 | 管理员、普通用户两组 6 位密码（默认 `123456`/`654321`）；本地都能开锁，仅管理员可进菜单；虚位密码最多 16 位、任意连续 6 位命中即可 |
| 错误锁定 | 连续错 5 次锁 60 秒，期间所有开锁方式被拒；键盘与蓝牙共用计数，成功开锁或认证后清零 |
| 门卡 | RC522 读 S50 的 4 字节 UID；本地菜单增删最多 7 张，已登记卡刷卡开锁 |
| 指纹 | AS608 做 1:N 搜索；本地或蓝牙管理员增删最多 8 枚；模板存 AS608 内，STM32 Flash 只存 ID 白名单 |
| 蓝牙 | BLE 模块（广播 `HC-06`）：`STATUS`、`OPEN`、`LOCK` 及 30 秒空闲的管理员会话，可远程改密码、查/删门卡、查/增/删/取消录入指纹；会话仅存 RAM |
| 执行机构 | PB13 高 → CH1 吸合 → 12V 电磁锁缩回；释放或掉电时弹簧弹出。默认 5 秒自动回锁，开锁时 `#` 立即上锁；暂无修改回锁时间的入口 |
| 显示与省电 | SSD1306 128×64 OLED 显示英文状态、掩码、菜单和提示；`LOCKED` 空闲 30 秒熄屏并 `WFI`，按键、刷卡、指纹或蓝牙开锁可唤醒 |
| 存储与架构 | Flash 末页存密码、卡 UID、指纹 ID 白名单和回锁秒数，CRC16 校验，无效恢复默认；裸机、无 RTOS/动态内存，SysTick 1ms，主循环轮询，串口中断只收发字节 |

**不包含**：人脸识别、自研手机 App、门磁/防拆/电池电压检测、深度 STOP 模式；蓝牙不能新增门卡或直接写入 UID/指纹模板。

### 1.3 工程现状 <a id="s1-3"></a>

- **编译**：Keil MDK 5.37 / Arm Compiler V6.18 下 `0 Error(s), 20 Warning(s)`，`Code=24050 RO-data=2274 RW-data=12 ZI-data=2708`；警告仅来自 ST 库/DFP 头文件（[构建记录](Objects/SmartDoorLock.build_log.htm)）。
- **主机测试**：密码/CRC 20 项、状态机 186 项、AS608 驱动 6 项，共 **212 项全部通过**；本文核实时用 MinGW GCC 13.1.0 重新编译运行确认。
- **实物测试**：按 [测试清单](docs/test_checklist.md) 的既有记录，OLED、键盘、密码/虚位/错误锁定、门卡、指纹、BLE、Flash 掉电保存、熄屏唤醒均通过；12V 锂电池 + LY03C 门锁已实测，四种开锁方式都驱动锁舌缩回、5 秒后弹出。该结论引用既有记录，未在本轮重测。
- **当前样机**：管理员 `123456`、普通用户 `654321`（均为演示用默认值，不是生产安全配置；详见[安全说明](SECURITY.md)）。

---

## 2. 零基础预备课 <a id="s2"></a>

### 2.1 需要哪些基础 <a id="s2-1"></a>

不要求先学过 STM32、Keil 或 RTOS。读代码需 C 基础（变量、分支循环、函数、数组、结构体、指针、十六进制与位运算）；接线需细心、耐心和万用表，全用成品模块与杜邦线，不需画 PCB。涉及 12V 锂电池建议先请有经验的人检查。

### 2.2 术语速查 <a id="s2-2"></a>

| 术语 | 白话解释 | 本项目对应 |
|---|---|---|
| MCU / 最小系统板 | 集成 CPU、内存、存储和外设接口的单芯片计算机；配好电源、时钟、复位的板子 | STM32F103C8T6，运行全部固件 |
| 裸机 / RTOS | 不装操作系统，自己写永不退出的主循环；RTOS 是负责任务调度的实时操作系统 | 裸机前后台；主循环 `App_Loop()`，中断做时基和串口接收 |
| 标准外设库 / Keil | ST 提供的函数库，用函数配置外设；Keil MDK 负责编辑、编译、下载 | 工程 `SmartDoorLock.uvprojx`，Arm Compiler 6 编译 |
| GPIO / 高低电平 | 通用输入输出引脚，高约 3.3V、低约 0V；上拉让输入默认保持高电平 | PB13 高 → 继电器吸合；键盘列输入用内部上拉 |
| UART / USART | 两根数据线 TX/RX 的异步串口，双方约定相同波特率，接线要交叉并共地 | USART2 接 AS608（57600），USART3 接 BLE（9600），USART1 调试（115200） |
| I2C / SPI | I2C 用 SCL、SDA 两线按地址区分设备；SPI 用 NSS、SCK、MISO、MOSI 四线同步通信 | OLED 用 I2C（PB6/PB7，地址 `0x78`）；RC522 用 SPI1，模块 `SDA` 是片选而非 I2C |
| BLE / GATT / Notify | 低功耗蓝牙；服务是功能分类，特征是数据信箱；WRITE 是手机写入，Notify 是模块主动把回复推给手机 | 样机广播 `HC-06`，服务 `0xFFE0`，特征 `0xFFE1` 可写/通知；非经典 SPP |
| Flash / UID / 1:N | Flash 断电仍保存、写前要擦除；UID 是门卡唯一编号，允许名单即白名单；1:N 是用当前指纹比对模块内 N 枚模板 | Flash 存配置、AS608 存模板；门卡存 4 字节 UID；搜索返回模板 ID 再查白名单 |
| 虚位密码 | 在真实密码前后随意加数字，输入串包含连续正确密码即可，防旁人偷看 | 本地键盘密码输入支持；管理员认证与蓝牙 `OPEN` 不支持 |
| CRC 校验 | 由数据算出的短校验值，数据损坏时通常对不上 | `Storage_Save()` 写 Flash 前算 CRC16，上电校验失败恢复默认值 |
| SWD / ST-Link | SWD 是 SWDIO、SWCLK 两线调试下载接口；ST-Link 是电脑 USB 转 SWD 的下载调试器，也可通过其 5V 引脚供电 | ST-Link 接 PA13(SWDIO)、PA14(SWCLK)、GND；供电时再接 5V，详见 2.3 与 5.2 |
| 低边开关 / WFI / STOP | 低边开关指开关接在负载与电源负极之间，切断负极回流路径；WFI 是等待中断指令，STOP 是更深度的低功耗模式 | 继电器串在门锁负极；“低边”不是低电压；本项目仅熄屏 + `__WFI()`，未用 STOP |

### 2.3 安全底线（动手前必读） <a id="s2-3"></a>

- **隔离两套电源**：12V 锂电池只给门锁回路供电，只通过继电器 CH1 的机械触点与逻辑侧耦合；**锂电池负极不要接 STM32、ST-Link、USB-TTL 或任何逻辑 GND**。
- **逻辑侧电压**：OLED、RC522、AS608 用 3.3V；BLE 模块的 VCC 和继电器线圈 VCC 用 5V；所有逻辑侧模块必须与单片机共地。不要给任何逻辑引脚接 12V。
- **整板供电二选一**：① USB 口接 5V 手机充电头（不要用会轻载断电的充电宝）；② 用 ST-Link 供电和调试——接好 `SWDIO/SWCLK/GND` 后，把 **ST-Link 的 5V 引脚接到板子的 5V 引脚**，即可同时烧录和测试，不必来回换电源。**不要用 ST-Link 的 3.3V 引脚接板子的 3.3V 引脚**：测试中这样接可能导致板子输出电压不够，继电器无法正常吸合（也可能 5V 轨无电、BLE/继电器不工作、MCU 欠压复位）。若板子由 USB 供电，ST-Link 侧只接 `SWDIO/SWCLK/GND`，不再接 5V/3.3V。
- **断电接线**：插拔杜邦线、改接螺丝端子前先断开 USB/ST-Link 电源与 12V 电池。核对极性和丝印、拧紧端子；锂电池用配套充电器，禁止短路、反接或拆解。
- **USB-TTL 可选**：只接 TX、RX、GND，不接 VCC（板子已由 USB 或 ST-Link 供电）。
- **先逻辑、后负载**：第一次上电先不接 12V 电池，只验证 OLED、键盘和继电器控制；逻辑侧正常后断电再接门锁回路。

---

## 3. 系统如何工作 <a id="s3"></a>

### 3.1 硬件总览 <a id="s3-1"></a>

![SmartDoorLock 系统硬件连接框图](docs/images/system_block.png)

输入：键盘、RC522 门卡、AS608 指纹、BLE 命令；大脑：STM32F103C8T6 跑状态机、权限、菜单和蓝牙协议；输出：OLED、PB13 继电器驱动的 12V 电磁锁、可选串口日志；存储：STM32 内部 Flash 保存配置，AS608 保存指纹模板。

### 3.2 软件分层与主循环 <a id="s3-2"></a>

![SmartDoorLock 软件主流程图](docs/images/software_flow.png)

软件分三层：**App 层**（[App/main.c](App/main.c)、[App/app.c](App/app.c)）管业务规则；**Hardware 层**（`Hardware/bsp_*.c`）封装各外设；**System 层**（`System/*.c`）提供时基、串口环形缓冲、Flash、密码匹配和 CRC；`RTE/` 是 Keil 的启动与标准库脚手架。

`main()` 依次初始化 SysTick、三路 USART、继电器、OLED、键盘、RC522、BLE、AS608、Flash 配置，调用 `App_Init()` 后进入 `while (1) { App_Loop(); }`。USART 接收中断只把字节放入环形缓冲区，协议在主循环解析，避免长时间占用中断。

| 项目 | 默认值 / 行为 |
|---|---|
| SysTick 时基 | 1ms；`SysTick_GetMs()` 返回开机毫秒数 |
| 轮询周期 | 键盘 10ms；RC522 100ms（连续 5 次没读到卡才算移开，消抖同理取两次一致）；AS608 150ms |
| 自动回锁 | 5 秒，保存在配置 `auto_lock_seconds`；开锁时开始计时 |
| 密码错误锁定 | 5 次 / 60 秒，键盘与蓝牙共用 |
| 输入/菜单超时 | 30 秒无操作返回 `LOCKED`（`UNLOCKED` 由回锁处理，`LOCKOUT` 由倒计时处理） |
| OLED 熄屏 | `LOCKED` 且无操作 30 秒关闭屏幕；仅熄屏并空闲 `WFI`，SysTick 仍运行 |
| 蓝牙管理员会话 | 30 秒空闲超时；通过会话检查的管理命令刷新；仅存 RAM |

### 3.3 一次开锁到底发生了什么 <a id="s3-3"></a>

以 `654321#` 为例：按数字进入 `PASSWORD`（星号掩码，`*` 清空、`B` 取消）→ `#` 后 `Password_MatchesAny()` 检查任意连续 6 位是否等于任一密码 → 成功调用 `App_Unlock()`：PB13 高、CH1 吸合、状态 `UNLOCKED`、记录 `s_unlock_ms` 与来源、清零失败计数，OLED 显示 `UNLOCKED / BY PASSWORD / AUTO LOCK 5s / #: LOCK`，串口输出 `UNLOCK BY PASSWORD` → `now - s_unlock_ms` 达 5 秒后 `App_Lock()` 拉低 PB13 释放、锁舌弹出；`UNLOCKED` 时 `#` 立即上锁。失败由 `App_AuthFailure()` 计数：前 4 次 `WRONG PASSWORD` 回 `LOCKED`，第 5 次进 `LOCKOUT`（`TOO MANY TRIES / WAIT 60s`），倒计时结束清零并回 `LOCKED`。

四种来源最终都调用 `App_Unlock()`，因此继电器动作、回锁、清零计数、结束蓝牙会话的行为一致：

| 方式 | 凭证 | 判断规则 | OLED 来源 |
|---|---|---|---|
| 本地密码 | 键盘输入 | 任意连续 6 位等于任一密码；最多 16 位，支持虚位 | `BY PASSWORD` |
| 门卡 | RC522 读 UID | 4 字节 UID 在已登记门卡列表中；仅 `LOCKED` 可刷开 | `BY CARD` |
| 指纹 | AS608 采集并 1:N 搜索 | 返回的模板 ID 在白名单中；仅 `LOCKED` 轮询开锁 | `BY FINGERPRINT` |
| 蓝牙 | 手机发 `OPEN 六位密码` | 完整 6 位精确等于管理员或普通用户密码；仅 `LOCKED` 可开，不支持虚位 | `BY BLUETOOTH` |

**权限边界**：各方式是独立的，任一有效凭证即可开锁，不要求组合；门卡不能进管理员认证或菜单；普通用户密码只能开锁，本地 `A` 管理员认证和蓝牙 `AUTH` 都只认完整 6 位管理员密码，但蓝牙 `OPEN` 两组密码都接受。

### 3.4 配置和指纹模板存在哪里 <a id="s3-4"></a>

- **STM32 内部 Flash 最后一页 `0x0800FC00`** 保存约 68 字节的 `AppConfig_t`：magic/version/size、管理员密码[6]、普通用户密码[6]、门卡数量与最多 7 张卡的 4 字节 UID、指纹数量与最多 8 个模板 ID、回锁秒数、保留字节、CRC16。密码为**明文**保存。
- 上电 `Storage_Init()` 校验 magic、版本、大小、数量范围与 CRC；任一无效即装载默认密码 `123456`/`654321`、空卡、空指纹、5 秒回锁并保存。修改密码、增删卡或指纹后 `Storage_Save()` 按“算 CRC → 关中断 → 解锁并擦除配置页 → 半字写入 → 回读校验 → 锁 Flash、恢复中断”执行。
- **AS608 内部**保存真正的指纹模板（ID 0～7），STM32 只存允许开锁的 ID 白名单。换空白模块、全片擦除或清空白名单后指纹需重新录入；本地录入会先删同 ID 旧模板再保存。

### 3.5 熄屏、休眠与“锁没锁”的区别 <a id="s3-5"></a>

逻辑状态由 `s_state` 决定（`LOCKED`、`PASSWORD`、`UNLOCKED`、`MENU`、`LOCKOUT` 等），OLED 亮灭由 `s_screen_on` 单独控制；熄屏不等于解锁，`LOCKED` 时亮屏仍是锁定。仅 `LOCKED`、亮屏且无操作 30 秒才关屏并置 `s_screen_on=0`，空闲执行 `__WFI()`；SysTick 每 1ms 仍唤醒且外设时钟未关，不是 STOP/待机。熄屏时任意键会点亮且仍被处理，刷卡、指纹检测或蓝牙成功开锁也会唤醒。`UNLOCKED` 不按熄屏计时；输入/菜单 30 秒无操作超时回 `LOCKED`。

---

## 4. 复刻准备：物料、软件与替代器件 <a id="s4"></a>

### 4.1 物料清单 <a id="s4-1"></a>

先按样机型号采购；外观相似不等于协议兼容。

| 类别 | 样机型号 / 规格 | 数量 | 用途与要点 |
|---|---|---|---|
| 主控板 | STM32F103C8T6 最小系统板 | 1 | 64KB Flash、20KB SRAM；需引出 GPIO 与 SWD 排针 |
| 下载器 | ST-Link 下载器 | 1 | SWD 下载调试，也可用 5V 引脚给整板供电（见 2.3、5.2） |
| 显示屏 | 0.96 寸 I2C OLED，SSD1306，128×64，4 针 | 1 | 3.3V；SCL=PB6、SDA=PB7，地址 `0x78`（7 位 `0x3C`） |
| 键盘 | 4×4 矩阵薄膜键盘或按键模块 | 1 | 无源 8 线；行列顺序见 5.2 |
| 门卡模块 / 卡 | MFRC-522（3.3V）+ S50（MIFARE Classic 1K）4 字节 UID 卡 | 各 1 以上 | SPI1；建议多备一张可随意增删的测试卡 |
| 指纹模块 | AS608 光学指纹模块（含配套排线/转接板） | 1 | 3.3V、UART 57600 8N1；模板保存在模块内部 |
| 蓝牙模块 | BLE 串口兼容模块，广播 `HC-06`，服务 `0xFFE0`，特征 `0xFFE1`（WRITE/NOTIFY） | 1 | VCC 5V、TX/RX 为 3.3V、9600 8N1；不是经典蓝牙 SPP |
| 继电器 | 3 路 5V 继电器模块，CH1 高电平触发 | 1 | 仅用 CH1，IN1 接 PB13；独立螺丝端子 `COM/NO/NC`；IN2/IN3 不用 |
| 门锁 | LY03C 电磁锁，DC12V / 0.4A，通电缩回、断电弹出，行程 10mm，XH2.54 | 1 | 由 12V 锂电池经 CH1 的 COM–NO 触点供电 |
| 门锁电源 | 12V / 2800mAh 锂电池组（3 节锂电，XH2.54）及配套充电器 | 1 | **只给门锁回路供电**，不接单片机/ST-Link/逻辑地 |
| 逻辑电源 | 5V 手机充电头 + USB 供电线 | 1（可选） | 与 ST-Link 5V 供电任选其一；不建议使用会轻载自动断电的充电宝 |
| 调试串口（可选） | USB-TTL 模块，3.3V TTL 电平 | 1 | 看启动/开锁日志；只接 TX、RX、GND，不接 VCC |
| 手机（可选） | Android 手机 + 支持 BLE Write/Notify 的调试助手 | 1 | 仅蓝牙开锁与远程管理需要，无自研 App |
| 线材与工具 | 杜邦线、小螺丝刀、万用表 | 若干 | 接线、拧紧端子、上电前测通断和电压 |

### 4.2 软件与工具链 <a id="s4-2"></a>

| 软件 / 组件 | 本工程验证的配置 | 用途 |
|---|---|---|
| Keil MDK / µVision | MDK-ARM Professional 5.37，Arm Compiler V6.18（`uAC6=1`） | 打开 [SmartDoorLock.uvprojx](SmartDoorLock.uvprojx) 编译下载；其他版本需自行验证 |
| 设备包 / RTE | `Keil.STM32F1xx_DFP.2.4.1`；RTE 含 `CMSIS:CORE`、`Device:Startup` 及标准外设驱动 ADC、DMA、EXTI、Flash、Framework、GPIO、I2C、RCC、SPI、TIM、USART | 缺失时用 Keil Pack Installer 安装；不要随意删减工程依赖组件 |
| MinGW-w64 GCC（可选） | 本次核对用 GCC 13.1.0，`gcc` 需在 PATH 中 | 在 PC 上编译运行主机测试，无需开发板 |
| Android BLE 调试助手（可选） | 支持扫描、Write、Notify | 手机端测试蓝牙命令 |

### 4.3 替代器件核对 <a id="s4-3"></a>

以下为替换前必须确认的条件，不代表任意替代件均已验证：

- **OLED**：SSD1306、I2C、3.3V、128×64、地址 `0x3C`；SPI 屏、SH1106 或地址不同者不适配。
- **AS608**：兼容其串口协议、默认 57600，口令验证及 Search/RegModel/StoreModel/DeleteModel 可用；其他型号不能直接替换，改过波特率/口令需恢复或同步改驱动。
- **蓝牙**：BLE GATT 串口透传、9600 8N1、`0xFFE0` 下 `0xFFE1` 可 Write/Notify（样机另有 `0xFFE2`）；经典 HC-06 SPP 不可用，UART 逻辑 3.3V。
- **继电器**：5V 线圈、高电平触发、CH1 对应 IN1、有独立 COM/NO/NC；低电平触发模块极性相反，不能直接换。
- **RFID 与卡**：MFRC-522 兼容 SPI、3.3V；4 字节 UID 的 S50 类卡，7 字节 UID 未支持。
- **键盘**：无源 4×4 矩阵，不同厂家排线顺序可能不同，错位时按实物调整行/列接线。
- **主控**：STM32F103C8T6，其他 STM32 系列或不同容量不能直接烧录本工程二进制。
- **电池与门锁**：电压、极性、接口和保护能力匹配，电池可供约 0.4A，继电器触点容量足够。

---

## 5. 硬件接线 <a id="s5"></a>

### 5.1 先分清两个供电域 <a id="s5-1"></a>

逻辑电和 12V 门锁回路没有共同的电气地，只通过继电器机械触点耦合：

```text
逻辑侧（所有逻辑模块共地；两种供电方式任选其一）
  A：USB 5V 电源（如 5V 手机充电头）→ 最小系统板 USB 口
  B：ST-Link 的 5V 引脚 → 最小系统板 5V 引脚（同时接 SWDIO、SWCLK、GND）
     ※ 不要接 ST-Link 的 3.3V 引脚到板子 3.3V 引脚，否则测试时可能输出电压不够、继电器无法吸合
  → 板上 3.3V 给 OLED、RC522、AS608；5V 给 BLE 模块 VCC、继电器线圈 VCC；GND 相互连接
USB-TTL（可选）：只接 TX、RX、GND，不给整板供电

执行侧（12V 门锁回路，独立供电，与逻辑侧不共地）
  锂电池 + ──直连──→ LY03C 电磁锁 +
  锂电池 − ─→ CH1 COM ─〔吸合时 COM–NO 导通〕─→ CH1 NO ─→ 电磁锁 −
  NC 空置；详细见 5.3，锂电池负极不接逻辑 GND
```

取电排针以开发板丝印为准。原则：OLED、RC522、AS608 不可接 5V；BLE 模块 VCC、继电器线圈 VCC 不可接 3.3V；12V 回路的地不能并入逻辑地。

### 5.2 逻辑侧引脚总表 <a id="s5-2"></a>

下表按功能名书写，实物排针位置与模块引脚排列（如 `VCC GND SCL SDA` 顺序）以丝印为准。

| 模块 / 功能 | 连接到 STM32 或电源 | 电压 / 电平 | 要点 |
|---|---|---|---|
| ST-Link 下载调试与可选取电 | 下载调试：`SWDIO`→PA13、`SWCLK`→PA14、`GND`→GND；若由 ST-Link 供电，再把 `5V`→板子 `5V` 引脚 | 5V 输入板子电源轨 | 不要用 ST-Link 的 `3.3V` 引脚接板子的 `3.3V` 引脚；接 5V 可同时烧录和测试。若板子另由 USB 5V 供电，只接前三个引脚 |
| 0.96 寸 OLED（SSD1306） | `VCC`→3.3V；`GND`→GND；`SCL`→PB6；`SDA`→PB7 | 3.3V | I2C1，地址 `0x78`；SCL/SDA 不是串口 |
| 4×4 矩阵键盘 | 行：`R1`→PA0、`R2`→PA1、`R3`→PA8、`R4`→PB0；列：`C1`→PB1、`C2`→PB5、`C3`→PB8、`C4`→PB9 | 无源，无需供电 | 行线开漏扫描，列线内部上拉，无需外接电阻 |
| RC522 RFID | `VCC`→3.3V；`GND`→GND；`SDA`(NSS)→PA4；`SCK`→PA5；`MISO`→PA6；`MOSI`→PA7；`RST`→PB15；`IRQ` 不接 | 3.3V，SPI | 模块 `SDA` 是 SPI 片选，不是 I2C；固件轮询，不用 IRQ |
| AS608 指纹 | `VCC`→3.3V；`GND`→GND；模块 `TXD`→PA3；模块 `RXD`→PA2 | 3.3V TTL，57600 8N1 | TX、RX 交叉：PA3 为 USART2_RX，PA2 为 USART2_TX；触摸引脚未用 |
| BLE 串口模块（广播 `HC-06`） | `VCC`→5V；`GND`→GND；模块 `RXD`→PB10；模块 `TXD`→PB11 | VCC 5V；TX/RX 3.3V，9600 8N1 | PB10 为 USART3_TX，PB11 为 USART3_RX；BLE 不是经典 SPP |
| 3 路继电器控制侧 | `VCC`→5V；`GND`→逻辑 GND；`IN1`→PB13 | 线圈 5V，高电平有效 | 只用 CH1；IN2/IN3 不接；样机还需接 RGND（见下） |
| USB-TTL 调试串口（可选） | 适配器 `RXD`←PA9；适配器 `TXD`→PA10；`GND`↔GND | 3.3V TTL，115200 8N1 | PA9 为 USART1_TX，PA10 为 USART1_RX；不接 VCC |
| 整板供电 | 任选 2.3 节方式 A 或 B | 5V | USB 口供电或 ST-Link 的 5V 供电均可；不要用 ST-Link 3.3V 引脚接板子 3.3V 引脚 |

补充要点：

- **OLED**：驱动固定 100kHz、等待超时 5000 次；实测 400kHz 配长杜邦线会不刷新、整屏常亮，不要随意改回 400kHz。
- **键盘**：典型排线顺序 `R1 R2 R3 R4 C1 C2 C3 C4`，以实物为准；行序对应 `1 2 3 A`、`4 5 6 B`、`7 8 9 C`、`* 0 # D`；不要把行/列接到电源或地。
- **继电器控制侧**：线圈 VCC 用 5V；样机模块的 `GND` 与 `RGND` 都接地（或按说明短接焊盘）；`D3` 是 CH1 指示灯而非电源灯；绝不能把 12V 接进控制侧。

### 5.3 12V 电磁锁执行回路：低边接法 <a id="s5-3"></a>

最终实物接法：**门锁正极与电池正极红线直连；CH1 的 COM–NO 串在门锁负极回流路径中，由继电器切断负极**。触点本身无极性，本项目统一采用低边接法，图纸、文档与测试均以此为准。

![12V 电磁锁低边开关执行回路接线图](docs/images/relay_wiring.png)

```text
12V 锂电池 +（红线）  ──────直连──────→  LY03C 电磁锁 +（红线）
12V 锂电池 −（黑线）  ────────────────→  继电器 CH1 COM
继电器 CH1 NO         ────────────────→  LY03C 电磁锁 −（黑线）
继电器 CH1 NC                          不接（空置）
```

门锁与电池均为 XH2.54 接口，继电器侧为螺丝端子，用 3 根杜邦线连接；线色以实物为准，按极性和丝印接线、拧紧端子，避免松脱碰线或反接。

- **开锁**：`PB13=1` → CH1 吸合 → COM–NO 闭合 → 负极接通 → 12V 加在门锁两端 → 锁舌缩回。
- **上锁**：`PB13=0` → 继电器释放 → COM–NO 断开 → 门锁断电 → 弹簧使锁舌弹出。上电初始化与 `App_Lock()` 都输出低电平；自动回锁、手动 `#`、掉电最终都靠释放继电器上锁。
- **安全**：只在断电时接线/改线；锂电池负极不接 STM32、ST-Link、USB-TTL 或逻辑 GND，12V 导线不能碰任何逻辑引脚、模块、USB 口或下载器；逻辑侧仍由 USB 5V 或 ST-Link 5V 独立供电。
- **续流二极管（尚未安装）**：当前三线回路无续流保护，长期或频繁动作建议在电磁锁线圈两端反向并联一只续流二极管（阴极接门锁 `+`、阳极接门锁 `−`，耐压与电流按 12V / 0.4A 及峰值选型），并确认线材、端子可靠。
- **验收**：以锁舌实际缩回/弹出为准，不能只看 CH1 指示灯或听吸合声。

### 5.4 上电前检查清单 <a id="s5-4"></a>

- [ ] 断电接线，插紧杜邦线、无裸露线头相碰、拧紧继电器端子；OLED、RC522、AS608 的 VCC 均接 3.3V，BLE 模块 VCC 与继电器线圈 VCC 均接 5V，逻辑模块与单片机 GND 相连（样机 `RGND` 也接地）；
- [ ] ST-Link 的 `SWDIO→PA13`、`SWCLK→PA14`、`GND→GND` 已接；若由 ST-Link 供电，其 `5V→板子 5V`，且未把 ST-Link `3.3V` 接板子 `3.3V`；若由 USB 供电，ST-Link 不接 5V/3.3V；USB-TTL 若接入只接 TX/RX/GND；
- [ ] 键盘行列、OLED 的 SCL/SDA、RC522 的 `SDA(NSS)` 与 MOSI/MISO、AS608 与 BLE 的 TX/RX 交叉关系均按 5.2 核对（RC522 的 SDA 不能接 PB7）；
- [ ] 若已接 12V 回路：`电池 +` 与 `门锁 +` 直连；`电池 −→CH1 COM`；`CH1 NO→门锁 −`；`NC` 空置；用万用表确认锂电池负极与 STM32/逻辑 GND 不导通，12V 未接到任何逻辑引脚；
- [ ] **首次上电先不接 12V 电池**，只给逻辑侧供电（USB 5V 或 ST-Link 5V），先完成第 6 节烧录和第 7 节本地检查；正常后断电再接电池和门锁。

---

## 6. 编译、烧录与主机测试 <a id="s6"></a>

### 6.1 用 Keil 编译并烧录 <a id="s6-1"></a>

1. 安装 Keil MDK 5.37（或兼容版）、`Keil.STM32F1xx_DFP.2.4.1`，确认 Arm Compiler V6.18 可用；缺包或编译器用 Pack Installer 安装，或在工程中选择已装的 Compiler 6。
2. 用 Keil 打开 [SmartDoorLock.uvprojx](SmartDoorLock.uvprojx)。工程已配置目标 STM32F103C8、RTE 组件与 ST-Link 调试器（见 [SmartDoorLock.uvoptx](SmartDoorLock.uvoptx)）。
3. 连接 ST-Link 的 `SWDIO→PA13`、`SWCLK→PA14`、`GND→GND`，再二选一供电：ST-Link 的 `5V` 接板子 `5V`（可边烧录边测试，**不要接 ST-Link 的 3.3V 引脚**）；或用 USB 线给最小系统板供 5V。Keil 的 Debug 选择 ST-Link Debugger、SWD；识别不到芯片先查接线、供电和驱动。
4. 执行 Rebuild All。验证环境下应为 `0 Error(s), 20 Warning(s)`、`Code=24050 RO-data=2274 RW-data=12 ZI-data=2708`；警告来自 ST 标准库/DFP 头文件。随后 Download 把 [Objects/SmartDoorLock.axf](Objects/SmartDoorLock.axf) 写入芯片并复位或重新上电。
5. `Objects/` 中的 `.axf` 是记录对应的预编译产物，复刻时仍应自行重编译确认工具链正常。

> 下载若勾选全片擦除（Erase Full Chip），STM32 最后一页配置会被擦掉：恢复默认密码 `123456`/`654321`，清空门卡与指纹白名单。操作前确认是否要保留已有配置。

### 6.2 在 PC 上运行主机测试 <a id="s6-2"></a>

无需开发板。安装 MinGW-w64 GCC 并确认 `gcc --version` 有输出，在项目根目录打开 PowerShell，进入 `tests` 后执行：

```powershell
cd tests

gcc -std=c99 -Wall -Wextra -Werror -I ../System test_logic.c ../System/password.c ../System/crc.c -o test_logic.exe
.\test_logic.exe

gcc -std=c99 -Wall -Wextra -I host_include -I ../App -I ../System -I ../Hardware test_app.c ../App/app.c ../System/password.c -o test_app.exe
.\test_app.exe

gcc -std=c99 -Wall -Wextra -Werror -I host_include -I ../Hardware -I ../System test_as608.c ../Hardware/bsp_as608.c -o test_as608.exe
.\test_as608.exe
```

Git Bash 下把 `cd tests` 换成相应路径、`.\test_xxx.exe` 写成 `./test_xxx.exe` 即可。预期输出：`20 tests run, 0 failed.`、`186 tests run, 0 failed.`、`test_as608: 6 tests run, 0 failed.`，合计 212 项通过。

- `test_logic` 直接编译 `System/password.c`、`crc.c`：测精确/虚位匹配与 CRC16（20 项）。
- `test_app` 直接编译真实 `App/app.c`、`System/password.c`，用 `tests/test_app.c` 与 `host_include` 模拟 OLED/键盘/RC522/AS608/BLE/继电器/存储/时钟，验证状态机、菜单、远程管理、蓝牙录入回滚、OLED 快照与精确回复（186 项）。
- `test_as608` 直接编译真实 `Hardware/bsp_as608.c`，以伪 USART2 应答验证默认口令、Search 的 page/score 解析与未匹配处理（6 项）。
- 主机测试证明软件逻辑，适合先理解项目和改码回归，但不能代替真实硬件验证；外设与掉电保存仍需按第 9 节实测。

---

## 7. 上机操作：本地功能 <a id="s7"></a>

> 假设已按第 5 章接好逻辑侧并按第 6 章烧录；首次上电建议先不接 12V 电池。OLED 显示的英文均为固件实际输出。

### 7.1 第一次上电 <a id="s7-1"></a>

只给逻辑侧上电（USB 5V 或 ST-Link 5V，12V 电池先不接）；可选 USB-TTL 115200 8N1 串口助手。复位后 OLED 先显示约 0.5 秒启动画面 `SMART LOCK / BASE FIRMWARE / STARTING...`，随后进入 `SMART LOCK / LOCKED / ENTER CODE / A: MENU`；CH1 默认释放，串口输出 `SmartDoorLock firmware ready`。锁定静置 30 秒熄屏是正常省电，按键点亮后门锁仍未解锁；屏幕无显示先看第 11 节。

### 7.2 键盘、密码与锁定 <a id="s7-2"></a>

```text
1  2  3  A
4  5  6  B
7  8  9  C
*  0  #  D
```

- 数字键用于输入密码/选择菜单；`#` 确认，开锁状态下 `#` 立即上锁；`*` 清空当前输入（添加门卡时也可取消）；`B` 返回/取消；`A` 仅在 `LOCKED` 可进入管理员认证；`C`、`D` 为保留键。无效按键忽略，例如 `UNLOCKED` 时只有 `#` 生效。
- **默认权限**：管理员 `123456` 可开锁、按 `A` 进入管理菜单、蓝牙 `AUTH`；普通用户 `654321` 只能开锁，不能进菜单或 `AUTH`。实际密码以板子 Flash 为准，全片擦除恢复默认并清空白名单。
- **本地开锁**：`LOCKED` 下按数字，OLED 标题 `PASSWORD`、星号掩码；输入 `654321#` 或 `123456#`，成功显示 `UNLOCKED / BY PASSWORD / AUTO LOCK 5s / #: LOCK`，CH1 吸合 5 秒后释放。`*` 清空、`B` 返回。
- **虚位密码**：本地密码输入最多 16 位，只要任意连续 6 位是有效密码即可，如 `9912345622#`。管理员认证（按 `A` 后）和蓝牙 `OPEN` 只接受精确 6 位，不支持虚位。
- **错误锁定**：本地密码/管理员认证错误、蓝牙 `OPEN`/`AUTH` 在 `LOCKED` 下错误或非 6 位数字均计一次失败：前 4 次本地提示 `WRONG PASSWORD`/`WRONG ADMIN PWD`、蓝牙 `ERR: PASSWORD`；第 5 次进入 60 秒 `LOCKOUT`（本地 `TOO MANY TRIES / WAIT 60s`，蓝牙 `ERR: LOCKOUT`），期间所有开锁方式被拒。倒计时结束或任何一次成功开锁/管理员认证/`AUTH` 均清零计数并恢复。

### 7.3 管理员菜单 <a id="s7-3"></a>

`LOCKED` 时按 `A`，在 `ADMIN PASSWORD` 界面输入管理员密码后按 `#`（默认 `123456#`）进入 `MENU`：`1 ADMIN PWD`、`2 USER PWD`、`3 ADD CARD`、`4 DEL CARD`、`5 FP MENU`、`6 EXIT`；`6` 或 `B` 返回 `LOCKED`。输入/菜单 30 秒无操作自动回 `LOCKED` 并提示 `TIMEOUT`。

| 功能 | 操作与提示 |
|---|---|
| 1 / 2 改密码 | 选 `1` 管理员或 `2` 普通用户 → 显示 `NEW ADMIN PWD` 或 `NEW USER PWD`，输入恰好 6 位后 `#`（不足提示 `NEED 6 DIGITS`）→ 在 `CONFIRM ADMIN` / `CONFIRM USER` 再输同一密码 `#`。一致则写 Flash，显示 `PASSWORD SAVED` 回主菜单；不一致提示 `PASSWORDS DIFFER` 重输；保存失败 `SAVE FAIL`。`*` 清空、`B` 取消。**管理员新密码务必牢记**，遗忘只能全片擦除恢复默认（并清空门卡/指纹白名单）。 |
| 3 添加门卡 | 按 `3` 显示 `ADD CARD`；若有卡在天线区先显示 `REMOVE CARD`，拿开直到 `SWIPE CARD`，再放上未登记的 S50 卡 → `CARD ADDED` 并写 Flash。已存在 `CARD EXISTS`；已满 7 张 `CARD FULL`；`B` 或 `*` 取消。 |
| 4 删除门卡 | 按 `4` 显示 `DEL CARD` 及序号列表（如 `1: 3B0DC661`），按 **列表序号** `1`～`7` 立即删除并保存，显示 `CARD DELETED` 回主菜单，无二次确认；删除后序号前移。无卡 `NO CARDS`，`B` 返回。 |
| 5 指纹子菜单 | 按 `5`：模块不可用提示 `FP NOT FOUND`，否则进 `FP MENU`（`1 ENROLL`、`2 DELETE`、`3 EXIT`/`B` 返回）。**录入**：`PLACE FINGER` 时放手指，`PLACE AGAIN` 时建议移开再放同一手指第二次 → `FP SAVED` 并分配最小空闲 ID `0`～`7`；满 8 枚 `FP FULL`，失败可能 `FP CAPTURE ERR`/`FP MATCH ERR`/`FP STORE ERR`，保存失败 `SAVE FAIL`；`B` 放弃。**删除**：显示 `USED: ...` 与 `ENTER ID`，按一位数 ID `0`～`7` 删除，成功 `FP DELETED`；不在白名单 `NO FP`，空 `NO FINGERPRINTS`。 |

### 7.4 门卡、指纹开锁与回锁熄屏 <a id="s7-4"></a>

- **门卡**：`LOCKED` 时刷已登记卡 → `UNLOCKED / BY CARD` 并吸合 5 秒；未登记卡 `UNKNOWN CARD` 不开锁。卡贴着只触发一次，移开约半秒（连续 5 次、每 100ms 没读到）后才能再刷；开机时卡已在感应区也先移开；`UNLOCKED`/菜单不处理刷卡开锁（添加门卡除外）。
- **指纹**：`LOCKED` 且白名单非空时每 150ms 轮询；已登记手指按压 → 1:N 搜索命中白名单 → `UNLOCKED / BY FINGERPRINT` 并回锁；未录入不开锁，模块返回页 ID 但不在白名单提示 `FP UNKNOWN`。录入/菜单期间不触发；蓝牙远程录入时本地搜索暂停，`OK: FP ADDED <id>` 后移开手指才恢复。
- **回锁与熄屏**：任意方式开锁默认 5 秒自动释放继电器，开锁后 `#` 立即上锁。`LOCKED` 无操作 30 秒只关闭 OLED 并 `WFI`，不改变锁定状态；任意键、刷卡、指纹或蓝牙开锁可点亮。输入/管理员认证/菜单等 30 秒无操作回 `LOCKED`，`LOCKOUT` 由 60 秒倒计时单独处理。

---

## 8. 蓝牙 BLE 远程管理与协议参考 <a id="s8"></a>

> 只做本地功能可先跳过本章，做第 9 节 BLE 验收时再读。行为以 `App_BtPoll()`、`App_BtProcessLine()`、`App_BtHandleAdminCommand()` 为准。

### 8.1 模块身份 <a id="s8-1"></a>

样机是 **BLE 串口兼容模块**（广播名 `HC-06`），服务 `0xFFE0`、特征 `0xFFE1` 支持 WRITE/NOTIFY（另有 `0xFFE2`）；不是经典蓝牙 SPP，手机须用支持 BLE Write/Notify 的 Android 调试助手。`bsp_hc06.*` 只是 USART3 透传封装（9600 8N1），不发 AT 指令；模块 VCC 接 5V，TX/RX 为 3.3V 逻辑。

### 8.2 手机连接与协议 <a id="s8-2"></a>

1. 给逻辑侧上电，确认 OLED 已启动；BLE 助手扫描连接 `HC-06`。
2. 进入服务 `0xFFE0`，打开 `0xFFE1` 的 **Notify**（回传若在其他特征则一并订阅）。
3. 向 `0xFFE1` 写 ASCII 命令；App 自动追加换行时只写命令本身，不要键入字面的 `\r\n`。不会追加则用 HEX 在末尾加 `0D 0A`，如 `STATUS` 发 `53 54 41 54 55 53 0D 0A`。
4. 回复由 Notify 返回，以 `\r\n` 分行，一条命令可能多行（表格省略行尾）；只在手机显示，不在 OLED，仅 `OPEN`/`LOCK` 等改变状态的命令会反映到 OLED（如 `UNLOCKED / BY BLUETOOTH`、`BT LOCK`）。

**行协议**：ASCII、不区分大小写（固件先转大写）；回车或换行结束一行，空行忽略；单行最多 39 个字符，超长整行丢弃且不报错；分隔符可用空格或逗号（推荐单空格），首尾不要加空格或注释。

### 8.3 会话与安全规则 <a id="s8-3"></a>

- `OPEN`/`AUTH` 密码须恰好 6 位数字、精确匹配，不支持虚位；`LOCKED` 下错误或格式不符计一次失败，与本地共用 5 次/60 秒锁定。`OPEN` 接受管理员或普通用户密码；已开锁回 `STATE: UNLOCKED`（不重新计时）；本地其余中间状态回 `STATE: BUSY`，不计失败。`AUTH` 仅限管理员且在 `LOCKED` 可用，否则 `ERR: BUSY`；成功只建会话，不开锁、不进本地菜单、不驱动继电器。
- 会话仅存 RAM；`AUTH` 成功及通过会话检查的 `PASSWD`/`CARD`/`FP` 命令刷新 30 秒空闲计时（后续参数错也已刷新），`STATUS`/`LOCK` 不刷新。`LOGOUT`、30 秒无管理命令、任意成功开锁、进入 `LOCKOUT`、本地操作离开 `LOCKED`、复位/掉电均使会话失效并取消未完成录入。无会话做管理命令回 `ERR: AUTH`；手机断开 BLE 固件不能立即感知，靠超时或主动 `LOGOUT`。

### 8.4 基础命令 <a id="s8-4"></a>

示例密码为默认值，改过请替换。

| 命令 | 作用与成功回复 | 说明 / 失败回复 |
|---|---|---|
| `STATUS` | 查询主状态：`STATE: LOCKED`、`STATE: UNLOCKED`、`STATE: LOCKOUT` 或 `STATE: BUSY` | `BUSY` 表示本地正在输入、认证、菜单、录入等；`LOCKOUT` 表示 60 秒锁定中 |
| `OPEN 654321` | 用 6 位密码开锁（管理员/普通用户均可），返回 `OK: UNLOCKED`，OLED 显示 `BY BLUETOOTH`，吸合 5 秒 | 仅 `LOCKED` 可开；已开锁 `STATE: UNLOCKED`，其他状态 `STATE: BUSY`；错误/非 6 位 `ERR: PASSWORD`，第 5 次 `ERR: LOCKOUT` |
| `LOCK` | 开锁状态立即上锁并释放继电器，返回 `OK: LOCKED`，OLED 短暂显示 `BT LOCK` | 已锁定 `STATE: LOCKED`；其他非开锁状态（含输入/菜单等）`STATE: BUSY` |
| `AUTH 123456` | 管理员认证，成功 `OK: ADMIN`，建立/刷新 30 秒会话，不改变锁定状态 | 只认管理员、仅 `LOCKED` 可认证，否则 `ERR: BUSY`；错误/非 6 位 `ERR: PASSWORD`，第 5 次 `ERR: LOCKOUT` |
| `LOGOUT` | 注销会话并取消未完成录入，回复 `OK: LOGOUT` | 无会话也这样回复，不影响机械状态 |

### 8.5 管理员命令（需先 `AUTH` 成功） <a id="s8-5"></a>

> **会真实修改配置并写 Flash，没有演示模式。** 测试前记录原密码/列表并准备可恢复数据（如可牺牲的测试卡）；管理员新密码务必记住。`<>` 是占位符，不要输入尖括号：如 `PASSWD USER 111111 111111`、`CARD DEL 1`、`FP DEL 0`。恢复默认：`PASSWD ADMIN 123456 123456`、`PASSWD USER 654321 654321`。

| 命令格式 | 作用与成功回复 | 说明 / 失败回复 |
|---|---|---|
| `PASSWD ADMIN <新6位> <再次输入>`、`PASSWD USER <新6位> <再次输入>` | 分别修改管理员/普通用户密码，成功 `OK: ADMIN PASSWORD` / `OK: USER PASSWORD`，立即生效并保存 | 两次都须 6 位数字且相同；格式错 `ERR: FORMAT`、不一致 `ERR: MISMATCH`（密码不变）、写 Flash 失败 `ERR: SAVE`、无会话 `ERR: AUTH` |
| `CARD LIST` | 只读列出：`CARDS: n`，随后每行 `CARD 序号: UID`（8 位大写十六进制） | 无卡只回 `CARDS: 0`；无会话 `ERR: AUTH` |
| `CARD DEL <列表序号>` | 删除 `CARD LIST` 中的对应项，成功 `OK: CARD DELETED` 并保存 | 序号只接受单个 `1`～`7` 且须存在，否则 `ERR: CARD`；格式错 `ERR: FORMAT`；保存失败 `ERR: SAVE`；删除后序号重排，连续删除先重新列表。蓝牙不能新增门卡 |
| `FP LIST` | 只读列出白名单：`FINGERPRINTS: n`，随后每行 `FP id` | 无记录回 `FINGERPRINTS: 0`；无会话 `ERR: AUTH` |
| `FP ADD` | 开始远程录入并分配最小空闲 ID（`0`～`7`），回 `OK: FP START <id>` 与 `FP PLACE 1`，此时尚未写入白名单 | 模块不可用 `ERR: FP`；已有录入/等待松手 `ERR: BUSY`；满 8 枚 `ERR: FP FULL`；无会话 `ERR: AUTH` |
| `FP CAPTURE` | 每次采集发一次：第一次成功回 `OK: FP CAPTURED 1` 与 `FP PLACE 2`；第二次成功合并保存并回 `OK: FP ADDED <id>`，加入白名单并写 Flash | 无录入、无手指、图像质量不足、匹配或存储失败等 `ERR: FP`；第二次失败放弃本次新模板；保存失败 `ERR: SAVE` 并回滚白名单、删除新模板 |
| `FP CANCEL` | 取消未完成的第一次/第二次采集，回 `OK: FP CANCEL`，之后等待手指离开再恢复本地搜索 | 无录入时也回 `OK: FP CANCEL`；已保存指纹不受影响 |
| `FP DEL <指纹ID>` | 删除指定 ID 的模块模板与白名单，回 `OK: FP DELETED` 并保存 | ID 只接受单个 `0`～`7` 且须存在；不存在/模块不可用/删除失败 `ERR: FP`；录入或等待松手期间 `ERR: BUSY`；保存失败 `ERR: SAVE`；无会话 `ERR: AUTH` |

蓝牙管理员只能改密码、查询/删除门卡、查询/新增/删除指纹；不能新增门卡，不能直接写 UID 或模板。远程新增指纹仍需人在 AS608 上按两次。

### 8.6 远程录入指纹流程 <a id="s8-6"></a>

以默认管理员密码、ID 0 空闲为例（实际 ID 以回复为准）：

```text
手机发 AUTH 123456                       → OK: ADMIN
手机发 FP ADD                            → OK: FP START 0 换行 FP PLACE 1
放稳手指后发 FP CAPTURE                   → OK: FP CAPTURED 1 换行 FP PLACE 2
移开稍停，再放同一根手指，发 FP CAPTURE     → OK: FP ADDED 0
移开手指后发 FP LIST                      → FINGERPRINTS: 1 换行 FP 0
```

每步先等回复再操作，全程在会话超时内；成功 `FP ADDED` 后移开手指、固件确认无手指后才恢复本地搜索。录入/等待松手期间本地搜索暂停，`FP ADD`/`FP DEL` 回 `ERR: BUSY`；本地操作离开 `LOCKED`、`OPEN` 成功、`LOGOUT`、`LOCKOUT` 或超时会取消未完成录入。稳定放置仍失败可重试，或 `FP CANCEL` 后移开手指重新 `FP ADD`。

### 8.7 错误码 <a id="s8-7"></a>

| 回复 | 含义与处理 |
|---|---|
| `STATE: BUSY` / `ERR: AUTH` | 本地正忙，等回到 `LOCKED`；无或过期会话，在 `LOCKED` 下重新 `AUTH` |
| `ERR: PASSWORD` / `ERR: LOCKOUT` | `OPEN`/`AUTH` 密码错误或非 6 位计一次失败；第 5 次返回 `ERR: LOCKOUT`，等 60 秒倒计时 |
| `ERR: BUSY` / `ERR: FORMAT` / `ERR: MISMATCH` | 指纹录入/等待松手时发 `FP ADD` 或 `FP DEL`，等恢复或 `FP CANCEL`；管理员命令格式错；`PASSWD` 两次不一致 |
| `ERR: CARD` / `ERR: FP` / `ERR: FP FULL` / `ERR: SAVE` / `ERR: COMMAND` | 门卡序号无效；指纹操作失败、ID 不存在或模块不可用；指纹已满 8 枚；写 Flash 失败（`FP ADD` 自动回滚，重试并重启核实）；未知命令或格式不符（查拼写、空格、结尾换行，无换行不处理） |

---

## 9. 复刻验收清单 <a id="s9"></a>

修改类测试前先记录当前密码/列表，准备可恢复的测试卡与手指，测完恢复默认密码 `123456`/`654321`。完整步骤与实测记录见 [docs/test_checklist.md](docs/test_checklist.md)。

- [ ] **A 编译与主机测试**：Rebuild All 在验证环境下 0 Error、20 Warning、`Code=24050`；三项主机测试分别 20、186、6 项，合计 212 项通过。
- [ ] **B 上电、显示与省电**：只给逻辑侧供电（USB 5V 或 ST-Link 5V），OLED 约 0.5 秒启动画面后进入 `SMART LOCK / LOCKED / ENTER CODE / A: MENU`，CH1 默认释放；`LOCKED` 静置约 30 秒 OLED 熄灭、门锁仍锁定，按键可点亮并正常处理输入。
- [ ] **B 密码、权限与锁定**：`654321#`、`123456#` 均显示 `UNLOCKED / BY PASSWORD` 并吸合约 5 秒，等待 5 秒自动回锁、开锁后 `#` 立即释放；`*` 清空、`B` 取消；`9912345622#` 虚位可开锁；`A → 654321#` 提示 `WRONG ADMIN PWD`，`A → 123456#` 进入 `MENU`。连续输错 5 次进入 `TOO MANY TRIES / WAIT 60s`，期间正确密码也不开锁，约 60 秒后恢复。
- [ ] **B 管理员数据**：菜单 `1`/`2` 两次一致提示 `PASSWORD SAVED`，断电重启新密码有效，之后恢复默认；两次不一致提示 `PASSWORDS DIFFER`。菜单 `3` 添加门卡（先移开旧卡直到 `SWIPE CARD`）显示 `CARD ADDED`，锁定刷卡 `UNLOCKED / BY CARD` 并 5 秒回锁、掉电仍有效，未登记卡 `UNKNOWN CARD` 不开锁；菜单 `4` 按序号删除显示 `CARD DELETED` 后该卡失效；卡不拿开只触发一次，移开约半秒可再刷。
- [ ] **B 指纹**：菜单 `5 → 1` 两次采集同一手指显示 `FP SAVED`；锁定按压显示 `UNLOCKED / BY FINGERPRINT` 并 5 秒回锁，掉电仍有效；`5 → 2` 按 `USED` 中的 ID 删除显示 `FP DELETED` 后该手指失效；未录入指纹不能开锁。
- [ ] **C 12V 执行回路**：断电按 5.3 接好低边回路，核对极性、端子拧紧、`NC` 空置，万用表确认锂电池负极与逻辑 GND 不导通。上电锁舌弹出；密码、门卡、指纹、蓝牙 `OPEN` 四种方式都使锁舌实际缩回、约 5 秒后弹出，开锁后 `#` 立即弹出；只以锁舌验收，不看指示灯。逻辑侧仍为 5V/3.3V、线圈 VCC=5V，未装续流二极管记为改进。
- [ ] **D 蓝牙基础**：Android BLE 助手连接 `HC-06`，看到 `0xFFE0` 并订阅 `0xFFE1` Notify；`status`（小写）返回 `STATE: LOCKED`；`OPEN 654321` 返回 `OK: UNLOCKED`、OLED 显示 `BY BLUETOOTH` 并驱动门锁；`LOCK` 返回 `OK: LOCKED` 并释放；错误/非 6 位密码返回 `ERR: PASSWORD`，与本地合计第 5 次 `ERR: LOCKOUT` 并锁定 60 秒。
- [ ] **D 管理员会话与远程管理**：未认证 `CARD LIST` 返回 `ERR: AUTH`；`AUTH 123456` 返回 `OK: ADMIN` 且不吸合；`PASSWD USER 111111 111111` 后可用 `111111` 开锁并恢复 `654321`，不一致/格式错返回 `ERR: MISMATCH`/`ERR: FORMAT`；对可牺牲测试卡做 `CARD LIST`/`CARD DEL`，对测试指纹做 `FP LIST`/`FP DEL`；`LOGOUT` 回 `OK: LOGOUT` 且管理命令 `ERR: AUTH`；认证后静置超过 30 秒、本地开锁、进入 `LOCKOUT` 或复位均使旧会话失效。
- [ ] **D 远程新增指纹**：`AUTH` → `FP ADD`（`OK: FP START <id>`、`FP PLACE 1`）→ 放手指 `FP CAPTURE`（`OK: FP CAPTURED 1`、`FP PLACE 2`）→ 移开再放同一手指 `FP CAPTURE`（`OK: FP ADDED <id>`）→ 移开手指后 `FP LIST` 出现新 ID 且本地可开锁；`FP CANCEL` 可取消未完成录入，录入期间 `FP DEL` 返回 `ERR: BUSY`；恢复默认密码并重启验证保存。

---

## 10. 读懂代码：推荐学习路线 <a id="s10"></a>

不要从 1900 行的 `app.c` 第一行硬啃。每读一个模块只问：它接收什么、输出什么、被谁调用。

### 10.1 分七步阅读 <a id="s10-1"></a>

1. **纯 C 逻辑**：[tests/test_logic.c](tests/test_logic.c)、[System/password.c](System/password.c)、[System/crc.c](System/crc.c)。看精确/虚位窗口匹配（`memcmp`）与 CRC16，先跑 6.2 节测试。
2. **启动与时基**：[App/main.c](App/main.c)、[System/sys_tick.c](System/sys_tick.c)、[System/ring_buffer.c](System/ring_buffer.c)、[System/sys_uart.c](System/sys_uart.c)、[System/stm32f10x_it.c](System/stm32f10x_it.c)。看初始化顺序、1ms 时基、为何串口中断只入环形缓冲而把解析留给主循环。
3. **简单输入输出**：[Hardware/bsp_relay.c](Hardware/bsp_relay.c)、[Hardware/bsp_keypad.c](Hardware/bsp_keypad.c)、[Hardware/bsp_oled.c](Hardware/bsp_oled.c)。看 GPIO 开关继电器、逐行扫描与两次一致消抖、`s_framebuffer[8][128]` 如何刷新。
4. **应用核心**：[App/app.c](App/app.c)、[App/app.h](App/app.h)。从 `AppState_t`、`App_Init`、`App_Loop`、`App_HandleKey`、`App_Unlock`、`App_Lock`、`App_AuthFailure`、`App_Render` 入手，走通“本地密码开锁成功”和“错误 5 次进入 LOCKOUT”。
5. **门卡与指纹**：[App/app.c](App/app.c) 的 `App_PollCard`、`App_AddCard`、`App_PollFingerprint`、`App_StartFpEnroll`，[Hardware/bsp_rfid.c](Hardware/bsp_rfid.c)、[Hardware/bsp_as608.c](Hardware/bsp_as608.c)。看读卡去重、AS608 帧头/长度/校验/应答、Search 的 page/score、模板与白名单分离。
6. **蓝牙协议**：[Hardware/bsp_hc06.c](Hardware/bsp_hc06.c)，[App/app.c](App/app.c) 的 `App_BtPoll`、`App_BtProcessLine`、`App_BtHandleAdminCommand`、`App_BtFpStart`、`App_BtFpCapture`、`App_BtFpCancel`、`App_BtAdminIsValid`、`App_BtRequireAdmin`。看字节成行、会话条件与失效位置、录入状态机及回滚。
7. **掉电保存**：[System/storage.c](System/storage.c)、[System/storage.h](System/storage.h) 及 AS608 的 Store/Delete。看结构字段、CRC、擦除/半字写/回读校验及保存触发点。

### 10.2 三个真实踩坑 <a id="s10-2"></a>

- **无符号时间戳下溢**：旧 `App_Loop()` 只读一次 `now`，轮询函数却把 `s_unlock_ms`/`s_last_activity_ms` 更新得更晚，`旧 now − 新时间戳` 溢出成约 40 多亿毫秒被误判超时，刚刷卡就回锁、菜单超时、熄屏。现于轮询后和超时处理后重新读取 `now`，`test_app.c` 以 2ms 模拟读卡延迟作回归。教训：无符号时间比较前，当前时间不得早于事件时间。
- **OLED 400kHz 不刷新**：长杜邦线下 I2C 不稳定，整屏停旧画面或常亮，键盘/状态机实际在跑却似无反应；降到 100kHz、超时 5000 后正常。教训：屏幕不刷新不等于死机，可用串口日志或听继电器区分。
- **AS608 搜索响应被丢弃**：旧 `BspAs608_Command()` 先把 `*response_length=0`，又拿它当缓冲区容量，截断全部响应；口令/录入/删除只看确认码仍正常，Search 的 4 字节 page/score 却永远读不到，指纹能录不能开。现改为清零前保存容量，新增直接编译真实驱动的 `test_as608.c`（6 项）。教训：不只看命令成功，要验证返回数据。详见 [调试记录](docs/debug_session_notes.md)。

### 10.3 给自学者的建议 <a id="s10-3"></a>

先读 `.h` 声明再读 `.c` 实现；改代码前跑主机测试留基线，每次只改一处并重跑；硬件结论用数据手册、万用表、串口日志或最小实验验证，不凭“灯亮”判正常。

---

## 11. 常见问题排查（FAQ） <a id="s11"></a>

> 先断电检查接线，再区分是供电、OLED、继电器还是 12V 回路的问题；不要带电插拔杜邦线。

- **OLED 不亮/不刷新/常亮**：先查供电（USB 5V 或 ST-Link **5V→板子 5V**，不要用 ST-Link 3.3V 引脚接板子 3.3V 引脚，否则测试中可能电压不足、继电器无法吸合）；再查 OLED 的 3.3V、GND、SCL=PB6、SDA=PB7，确认 I2C 为 100kHz/超时 5000 而非 400kHz。屏幕不刷新时可看 USB-TTL 的启动/开锁日志，或在 `LOCKED` 下输入 `654321#` 听继电器：刚开锁 5 秒内只有 `#` 有效，按 `A` 后输 `654321#` 属于管理员密码错误。
- **按键没反应或密码总错**：确认状态——`UNLOCKED` 只有 `#` 立即上锁，`LOCKOUT` 所有键忽略 60 秒，管理员认证只认默认 `123456#`，`C`、`D` 为保留键。密码可能已改过，默认值只在配置无效/全片擦除后恢复；用 USB-TTL 看日志，或确认无需旧配置后全片擦除重烧（会清空白名单）。某行/列错位查排线顺序，全无反应先排除 OLED 冻结与供电。
- **继电器不吸合 / 吸合了锁舌不动**：OLED 显示开锁但继电器不吸合，查 PB13→IN1、高电平触发、线圈 VCC=5V、GND 共地及样机 `RGND`、`D3` 是否为 CH1 指示灯。若吸合但门锁不动，断电查低边回路：红色 `电池 +`→`门锁 +` 直连，`电池 −→COM`、`NO→门锁 −`、`NC` 空置，端子拧紧、电池有电；以锁舌验收，未装续流二极管不影响正常通电。
- **手机搜不到/连不上/无回复**：样机是 BLE 模块（广播名 `HC-06`），不是经典 SPP，须用 BLE 调试助手。查 VCC=5V、TX/RX 交叉、共地；在 `0xFFE0` 下打开 `0xFFE1` Notify 并向它写 ASCII，以回车/换行结束（不自动追加就用 HEX 加 `0D 0A`，不要键入字面反斜杠）。回复只在手机 Notify；`ERR: COMMAND` 查拼写/空格/换行，`ERR: AUTH` 在 `LOCKED` 先 `AUTH`，`STATE: BUSY` 等本地回到 `LOCKED`。
- **指纹录不上/提示错误/开不了锁**：`FP NOT FOUND` 查 3.3V、GND、模块 TXD→PA3、RXD→PA2，以及是否仍为默认 57600 和口令。`FP CAPTURE ERR`/`FP MATCH ERR`/`FP STORE ERR`/`ERR: FP` 多因按压不稳或两帧不同手指：`PLACE AGAIN` 时移开再放稳同一手指重试，远程失败可 `FP CANCEL` 后重新 `FP ADD`。`FP FULL`/`ERR: FP FULL` 表示满 8 枚，先删除不用的。确认成功提示 `FP SAVED`（远程 `OK: FP ADDED <id>`）；全片擦除或换空白模块后须重新录入，远程录入后移开手指等本地搜索恢复。
- **门卡加不上/刷了无反应/只能刷一次**：`REMOVE CARD` 时先把卡移开直到 `SWIPE CARD`；`CARD EXISTS` 已登记，`CARD FULL` 已满 7 张，`UNKNOWN CARD` 未登记或被删。同一张卡贴着只触发一次，移开约半秒可再刷；只支持 4 字节 UID 的 S50 类卡；添加只能在本地管理员菜单，蓝牙不能添加。
- **密码/设置丢失或总是恢复默认**：配置页仅在 magic/version/size/数量/回锁范围/CRC 全部有效时加载；校验失败、全片擦除、换芯片或保存时断电都会回默认密码与空门卡/空指纹。`SAVE FAIL`/`ERR: SAVE` 表示写 Flash 失败，结果可能只在 RAM 或未保存，改完请重启核实。密码明文存储且无查看入口，忘记管理员密码只能全片擦除。
- **主机测试编译/运行失败**：确认从项目根目录 `cd tests`、按 6.2 节保留相对路径、`gcc --version` 有输出且为 MinGW-w64 GCC；目录已有编译好的 `test_*.exe` 也可直接运行。

---

## 12. 已知限制与后续改进 <a id="s12"></a>

### 12.1 已知限制 <a id="s12-1"></a>

- **安全性**：管理员与普通用户密码以明文存在内部 Flash，未哈希；蓝牙应用层无 CRC 校验，也没有独立加密认证设计；管理员会话只在 RAM、靠 30 秒空闲超时，模块无连接状态脚，手机断开不能立即感知。仅适合课程设计与学习，**不适合直接用于真实住宅或商用安防**。
- **可靠性**：无独立看门狗；配置每次保存整页擦除再写、无磨损均衡，不宜频繁修改；保存中断电可能校验失败，下次上电回默认。
- **低功耗与边界**：仅锁定 30 秒熄屏 + `WFI`，无深度 STOP/待机、门磁、防拆、电池电压检测；无自研 App、无人脸识别；蓝牙不能新增门卡或直接写 UID/模板，远程录指纹仍需物理按压两次；回锁时间固定默认 5 秒；仅支持 4 字节 UID 的 S50 类卡与 AS608 的 ID 0～7；程序跑飞无硬件兜底。
- **执行回路**：12V 三线回路尚无续流二极管，长期或频繁动作存在线圈反电动势风险。

### 12.2 后续改进方向 <a id="s12-2"></a>

线圈两端反向并联合适的续流二极管，改善端子/线材与浪涌保护；密码加盐哈希；配置双页冗余与磨损均衡；启用独立看门狗并评估 STOP 等低功耗；增强蓝牙校验、配对与会话安全并开发自研 App；增加门磁、防拆、电池电压检测与多用户管理。修改后同步源码、测试、README 与 `docs/` 对应文档并重新验证。

---

## 13. 目录与文档索引 <a id="s13"></a>

**目录**：`App/`（`main.c`、`app.c/.h`：入口、状态机、认证、菜单、业务与 BLE）；`Hardware/`（`bsp_*.c/.h` 外设驱动）；`System/`（`sys_tick/sys_uart/ring_buffer/storage/password/crc/stm32f10x_it`）；`RTE/`、`Objects/`、`Listings/`（Keil 配置与编译输出）；`tests/`（主机测试与 [README](tests/README.md)）；`docs/`（见下）。

**文档**：

- [software_design.md](docs/software_design.md)：设计取舍、调度、状态机、模块、Flash、低功耗、限制与修复记录。
- [test_checklist.md](docs/test_checklist.md)：主机与实物测试步骤、结果记录及远程管理验证。
- [debug_session_notes.md](docs/debug_session_notes.md)：真实调试过程与缺陷定位、修复记录。
- 配图位于 `docs/images/`，可用 [generate_diagrams.py](docs/images/generate_diagrams.py) 重新生成。

## 参与改进与持续更新 <a id="contribute"></a>

SmartDoorLock 是一个仍在成长的嵌入式学习项目，欢迎提交可复现的缺陷报告、文档修正、测试补充与新功能建议。参与前请阅读 [CONTRIBUTING.md](CONTRIBUTING.md)，并遵守[行为准则](CODE_OF_CONDUCT.md)。

- **发现了 Bug 或文档错误？** 请先搜索已有 [Issues](https://github.com/Qmoony/SmartDoorLock/issues)，再到 [新建 Issue](https://github.com/Qmoony/SmartDoorLock/issues/new/choose) 选择对应模板。请附上复现步骤、运行环境、预期与实际结果。
- **想直接改进代码或文档？** Fork 本仓库，在独立分支修改并运行[主机测试](tests/README.md)，然后向本仓库 `main` 分支提交 Pull Request。提交前请确认没有混入个人文档、真实密钥、构建产物或无关改动。
- **发现安全漏洞？** 请勿公开发布含利用细节的 Issue，先按 [SECURITY.md](SECURITY.md) 私下报告。本项目仅用于学习，默认密码和明文存储等限制见第 12.1 节。

## 许可证 <a id="license"></a>

除 `RTE/` 等第三方文件中另有版权或许可声明的部分外，本项目原创代码、文档与配图采用 [MIT License](LICENSE) 发布。第三方组件归属见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。欢迎在遵守各自许可的前提下学习、修改与分发。

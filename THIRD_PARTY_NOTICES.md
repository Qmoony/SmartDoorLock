# 第三方组件与许可说明

本项目原创的代码、文档与配图采用根目录 [LICENSE](LICENSE) 中的 MIT License。下列第三方文件不适用 MIT，其版权与许可仍归原权利人，并以各文件头的声明为准。

| 位置 | 来源 / 版权 | 许可说明 |
|---|---|---|
| `RTE/Device/STM32F103C8/RTE_Device.h`（以及同目录的原始副本） | Arm Limited | Apache License 2.0，文件头含 SPDX 标识；许可全文见 [LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt) |
| `RTE/Device/STM32F103C8/stm32f10x_conf.h`、`system_stm32f10x.c`、`startup_stm32f10x_md.s`（以及同目录的原始副本） | STMicroelectronics | 文件头注明版权归 STMicroelectronics 所有，适用其原有软件许可条款；本项目未对这些文件重新授权 |

`RTE/_Target_1/RTE_Components.h` 是构建环境使用的自动生成配置，不包含额外声明。

如果你修改或再分发本项目，请同时遵守上述第三方条款；如果你认为某处归属或声明需要更正，请提交 Issue。

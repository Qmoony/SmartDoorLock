# 参与贡献

感谢你愿意改进 SmartDoorLock。无论是固件、硬件驱动、测试、文档还是新手教程，只要能让项目更可靠、更容易学习，都欢迎贡献。

## 先搜索、再沟通

- 提交前请先搜索已有 Issue 和 Pull Request，避免重复。
- 可复现的缺陷或文档错误，请使用仓库的 Issue 模板。
- 新功能、较大规模重构、引入新外设或改变通信协议，建议先开 Issue 说明使用场景和方案，确认方向后再投入实现。
- 安全漏洞不要公开提交，请按 [SECURITY.md](SECURITY.md) 私下报告。

## 开发环境与可验证范围

- 固件工程：[SmartDoorLock.uvprojx](SmartDoorLock.uvprojx)，使用 Keil MDK 与 STM32F10x 标准外设库，目标芯片为 STM32F103C8T6。
- 主机测试：在 PC 上用 GCC 编译，不需要开发板。测试说明见 [tests/README.md](tests/README.md)。
- 实物行为仍需开发板、接线和外设验证；CI 只能运行主机测试。提交或评审时请如实说明哪些项目已实测、哪些仅完成主机测试。

## 本地检查

在仓库根目录用 Bash 或 Git Bash 可运行与 CI 相同的三组主机测试：

```bash
mkdir -p build/host-tests
gcc -std=c99 -Wall -Wextra -Werror -I System tests/test_logic.c System/password.c System/crc.c -o build/host-tests/test_logic
./build/host-tests/test_logic
gcc -std=c99 -Wall -Wextra -I tests/host_include -I App -I System -I Hardware tests/test_app.c App/app.c System/password.c -o build/host-tests/test_app
./build/host-tests/test_app
gcc -std=c99 -Wall -Wextra -Werror -I tests/host_include -I Hardware -I System tests/test_as608.c Hardware/bsp_as608.c -o build/host-tests/test_as608
./build/host-tests/test_as608
```

三组测试预期分别为 20、186、6 项通过，共 212 项。修改外设驱动或真实硬件相关行为时，还应在测试清单或 PR 中补充对应的实板验证结果。

## 代码与文档约定

- 遵循现有模块分层与命名（`App_`、`Bsp_`、`Sys_` 等），保持裸机前后台架构；不要顺带引入无关格式化、重构或新依赖。
- 修复缺陷时应尽量补一个能在旧代码上失败的回归测试；主机测试使用 `tests/host_include` 的模拟外设，不直接依赖板子。
- 用户可见行为改变时，同步更新 [README.md](README.md)、[软件设计说明](docs/software_design.md) 和 [测试清单](docs/test_checklist.md) 中受影响的说明。
- 不提交真实密码、密钥、个人文档、本地绝对路径、个人信息或其他敏感材料；也不要提交构建产物和 Keil 用户配置。仓库中的默认密码仅为课程演示值。
- 新增第三方代码或素材时，请在 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) 记录来源和许可，不要提交无法确认授权的内容。

## 分支与 Pull Request

1. 从最新 `main` 创建主题分支，例如 `fix/relay-timeout` 或 `docs/wiring-clarification`。
2. 每个 PR 聚焦一个目的，提交信息说明改了什么以及为什么。
3. 填写 Pull Request 模板，附上验证命令与结果；涉及硬件的改动请写清接线、供电和实测现象。
4. 维护者可能会请求补充测试或缩小变更范围；评审通过后由维护者合并。请保持讨论就事论事。

## 许可与行为准则

除非另有明确声明，你有意提交的原创贡献将按本仓库的 [MIT License](LICENSE) 授权；第三方文件继续适用其原有许可。请只提交你有权贡献的内容。参与本项目即表示同意遵守[行为准则](CODE_OF_CONDUCT.md)。

# PureBE 工程指南（AGENTS）

## 上下文省流铁律（必读）

1. **按需读文档**：动工前仅按当前任务查阅 [docs/README.md](docs/README.md) 路由到的目标文档，不要整目录通读 `docs/`。
2. **禁止读取构建缓存**：严禁扫描或读取 `build/`、`out/`、`.cache/`、`dist-release/`。
3. **静默最小验证**：日常修改优先执行 `mise run build:quiet` 或针对单个测试执行 `ctest --preset core -R <test_name> --output-on-failure`，避免全量重复构建。

---

## 项目概览

**PureBE** 是 KuroBridge 的**纯基岩版（Bedrock Edition）原生 C++20 服务端实现**——`kurobridge-ws` 协议的原生 WebSocket 服务端，对标 Java 版纯净线 `PureJE`。专注官方 BDS 衍生原生生态（Endstone + LeviLamina）并提供独立原生验证宿主，零 Node.js、零子进程、零 IPC、零嵌入式胶水。

当前仓库模块结构（见 [CMakeLists.txt](CMakeLists.txt) 与 [CMakePresets.json](CMakePresets.json)）：

| 模块 / 目录 | 命名空间 / 定位 | 职责 |
| :--- | :--- | :--- |
| `core/` | `kurobridge::purebe::core` | 零平台 API 核心静态库：`protocol/`（完整编解码与 22 种消息体）、`server/`（零依赖跨平台 RFC 6455 `NativeWsServer` + `PeerSession` + `CommandOutputChunker` + `KbLogger`）、`business/`（JSONC 配置体系 + `ConfigBindingStore` + `ForwardRules` + `AdminTable` + `MessageFormatter` + `WhitelistService` + `BridgeRelay` + `BridgeRuntime`） |
| `platforms/endstone/` | `kurobridge::purebe::endstone` | Endstone C++ 插件薄壳（Windows / Linux），默认关闭构建，需 `--preset endstone` 开启 |
| `platforms/levilamina/` | `kurobridge::purebe::levilamina` | LeviLamina 原生 C++ Mod 薄壳（Windows MSVC），默认关闭构建，需 `--preset levilamina` 开启 |
| `platforms/standalone/` | `kurobridge::purebe::standalone` | 零外部 SDK 依赖的独立原生验证宿主，默认随 `core` 预设开启，用于本地联调与冒烟验证 |
| `tests/` | `kurobridge::purebe::test` | 7 项 CTest 单元测试，含 25 份 / 59 帧 `Protocol` 金样本三件套守卫（`tests/fixtures/`） |
| `scripts/` | 维护脚本 | 金样本刷新（`refresh-fixtures.ts`）与源码格式化（`format.ts`） |

---

## 硬性约束

1. **零胶水**：严禁引入 Node.js、Python 外部运行胶水、子进程、IPC 或嵌入式协议端代码与配置段。
2. **严格分层**：`core/` 严禁包含任何 Endstone、LeviLamina 或平台专属 UI/插件头文件；`platforms/*` 只做生命周期、事件采集、主线程调度、命令执行与广播桥接，严禁编写协议编解码或会话状态机。
3. **轻量依赖白名单**：核心层坚持轻量最小依赖原则，当前仅内嵌 vendored 单头 `nlohmann/json`（位于 `core/third_party/`），网络层直接使用系统原生 Winsock2 / POSIX socket，严禁引入重型框架；格式化与静态检查严禁修改 `core/third_party/`。
4. **协议 SSOT 与金样本门禁**：姊妹仓 `../Protocol` 是 `kurobridge-ws` 线协议的唯一可编辑来源。本仓协议版本常量定义于 [core/include/kurobridge/purebe/core/protocol/protocol_versions.hpp](core/include/kurobridge/purebe/core/protocol/protocol_versions.hpp)，金样本来源登记于 [tests/fixtures/PIN.md](tests/fixtures/PIN.md)；协议演进时同步更新常量并执行 `mise run fixtures` 刷新。
5. **全程简体中文、零 Emoji**：回复、代码注释、文档与提交信息统一使用简体中文，严禁 Emoji；文档与注释只写现行机制与不变量，不写日期戳、阶段编号或流水账。

---

## 代码风格

- **语言基线**：统一 C++20（`CMAKE_CXX_STANDARD 20`、`CMAKE_CXX_EXTENSIONS OFF`），UTF-8 编码，严格告警转错误（GCC/Clang：`-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror`；MSVC/clang-cl：`/utf-8 /W4 /WX /permissive-`）。
- **格式化**：遵循根 [.clang-format](.clang-format)（4 空格缩进、100 列宽、LF 行尾、指针/引用左对齐），可通过 `mise run format` 统一格式化自研 C++ 源码（自动跳过 `core/third_party/`）。
- **日志与错误**：核心层日志统一通过注入的 `KbLogger` 输出，严禁在 `core/` 内直调平台日志或静默吞错。
- **提交规范**：遵循简体中文语义前缀（`feat:` / `fix:` / `docs:` / `chore:` / `test:` / `ci:`）。

---

## 工作流与门禁

构建入口收口于 [CMakePresets.json](CMakePresets.json) 与 [mise.toml](mise.toml)：

```bash
mise run build:quiet            # 静默全量门禁：配置 + 编译 core 与 standalone + 运行全部 7 项 ctest
mise run test                   # 构建并运行全部单元测试
mise run format                 # 使用 clang-format 格式化自研 C++ 源码（跳过 core/third_party）
mise run fixtures               # 从 npm @kuro-bridge/protocol 刷新金样本（需网络）
cmake --preset core             # 手动配置 core portable 构建
cmake --build --preset core     # 手动编译 core、standalone 与单元测试
ctest --preset core             # 手动运行单元测试
```

---

## 文档地图

按需查阅，完整索引见 [docs/README.md](docs/README.md)：

- **系统架构**：[架构总览](docs/architecture/overview.md)
- **平台薄壳**：[Endstone 薄壳](platforms/endstone/README.md) · [LeviLamina 薄壳](platforms/levilamina/README.md)
- **协议金样本**：[金样本 pin 登记](tests/fixtures/PIN.md)

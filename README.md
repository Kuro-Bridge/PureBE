# PureBE

`Kuro-Bridge/PureBE` 是 KuroBridge 生态的**纯基岩版（Bedrock Edition）原生 C++20 服务端实现**，对标 Java 版纯净线 [PureJE](https://github.com/Kuro-Bridge/PureJE)。

## 定位与边界

- **原生零胶水**：纯 C++20 单体插件架构，零 Node.js、零子进程、零 IPC、零嵌入式对端。
- **专注 BDS 原生生态**：通过零平台 API 的 `core` 静态库统一承载 `kurobridge-ws` 协议编解码（22 种消息体）、零依赖跨平台 RFC 6455 原生 WebSocket 服务端（`NativeWsServer` + `PeerSession` + `CommandOutputChunker`）与核心业务逻辑（JSONC 配置体系、`ConfigBindingStore`、`ForwardRules`、`AdminTable`、`MessageFormatter`、`WhitelistService`、`BridgeRelay`、`BridgeRuntime`）；平台层提供 **Endstone**（Windows / Linux）、**LeviLamina**（Windows MSVC）C++ 薄壳，以及零外部 SDK 依赖的 **Standalone** 独立验证宿主。
- **协议 SSOT**：唯一协议源为 [Protocol](https://github.com/Kuro-Bridge/Protocol)（`@kuro-bridge/protocol`），本仓通过 25 份 / 59 帧金样本三件套守卫保持逐帧一致。
- **生态分工**：Java 版服务端（Paper / Spigot / Folia / BungeeCord / Velocity / Fabric / NeoForge 及 Geyser 场景）请前往 `PureJE`；跨端全量线（含内嵌协议端）请前往 [Omni](https://github.com/Kuro-Bridge/Omni)。

## 目录结构

```text
core/                 零平台 API 的 C++20 核心静态库（protocol / server / business）
platforms/endstone/   Endstone C++ 插件薄壳（Windows / Linux）
platforms/levilamina/ LeviLamina 原生 C++ Mod 薄壳（Windows MSVC）
platforms/standalone/ 零外部 SDK 依赖的独立原生验证宿主（本地联调与冒烟）
tests/                7 项 CTest 单元测试与协议金样本三件套守卫（tests/fixtures/）
scripts/              金样本刷新（refresh-fixtures.ts）与源码格式化（format.ts）
docs/                 架构与开发文档
```

## 快速构建

依赖：CMake >= 3.29、Ninja、任意 C++20 编译器（Clang / GCC / MSVC）。

```bash
cmake --preset core
cmake --build --preset core
ctest --preset core
```

或通过 `mise` 统一入口执行：

```bash
mise run build:quiet
mise run format
```

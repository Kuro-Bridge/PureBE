# PureBE

`Kuro-Bridge/PureBE` 是 KuroBridge 生态的**纯基岩版（Bedrock Edition）原生 C++20 服务端实现**，对标 Java 版纯净线 [PureJE](https://github.com/Kuro-Bridge/PureJE)。

## 定位与边界

- **原生零胶水**：纯 C++20 单体插件架构，零 Node.js、零子进程、零 IPC、零嵌入式对端。
- **专注 BDS 原生生态**：通过零平台 API 的 `core` 静态库统一承载 `kurobridge-ws` 协议、WS/WSS 服务端与核心业务逻辑，平台层分别提供 **Endstone**（Windows / Linux）与 **LeviLamina**（Windows）C++ 薄壳。
- **协议 SSOT**：唯一协议源为 [Protocol](https://github.com/Kuro-Bridge/Protocol)（`@kuro-bridge/protocol`），本仓通过金样本门禁保持逐帧一致。
- **生态分工**：Java 版服务端（Paper / Spigot / Folia / BungeeCord / Velocity / Fabric / NeoForge 及 Geyser 场景）请前往 `PureJE`；跨端全量线（含内嵌协议端）请前往 [Omni](https://github.com/Kuro-Bridge/Omni)。

## 目录结构

```text
core/                 零平台 API 的 C++20 核心静态库（protocol / server / business）
platforms/endstone/   Endstone C++ 插件薄壳（Windows / Linux）
platforms/levilamina/ LeviLamina 原生 C++ Mod 薄壳（Windows MSVC）
tests/                CTest 单元测试与协议金样本门禁（tests/fixtures/）
scripts/              金样本刷新等维护脚本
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
```

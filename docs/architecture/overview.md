# 架构总览

PureBE 是面向 Minecraft 基岩版官方 BDS 原生生态的**纯 C++20 `kurobridge-ws` 服务端实现**，零 Node.js、零子进程、零 IPC。

## 模块分层

```text
core/                  kurobridge::purebe::core        协议层 + WS/WSS 服务端抽象 + 业务运行时（零平台 API）
platforms/endstone/    kurobridge::purebe::endstone    Endstone C++ 插件薄壳（Windows / Linux）
platforms/levilamina/  kurobridge::purebe::levilamina  LeviLamina 原生 C++ Mod 薄壳（Windows MSVC）
tests/                 kurobridge::purebe::test        CTest 单元测试与协议金样本契约校验
```

### 依赖方向

- `platforms/endstone` → `core`
- `platforms/levilamina` → `core`
- `tests` → `core`
- `core` 不依赖任何游戏服务端 SDK、平台插件头或 UI 框架。

## `core` 内部三层

1. **`protocol/`**：`kurobridge-ws` 线协议版本常量（`ProtocolVersions`）、帧模型、编解码与版本兼容校验。
2. **`server/`**：统一日志抽象（`KbLogger`）、WS/WSS 服务端接口（`WsServer`）、连接状态机与超时/心跳管理。
3. **`business/`**：配置模型（`PureConfig`）、平台反向能力契约（`PlatformAdapter`）与生命周期协调器（`BridgeRuntime`）。

## 平台薄壳契约

所有平台薄壳均通过实现 `PlatformAdapter` 与 `KbLogger` 接入 `BridgeRuntime`：

- `platform_name()`：返回平台标识（`endstone` / `levilamina`）。
- `run_on_main_thread(task)`：将回调安全切回 BDS 主线程执行。
- `broadcast_message(message)`：向游戏内广播跨服/群聊消息。
- `execute_command(command)`：以服务端控制台权限执行命令并返回输出。

## 与 `Omni` / `PureJE` 的分工

| 维度 | Omni（全量线） | PureJE（JE 纯净线） | PureBE（BE 纯净线） |
| :--- | :--- | :--- | :--- |
| 目标生态 | JE + BE 跨端 | Paper / Bungee / Velocity / Fabric / NeoForge | Endstone / LeviLamina（BDS 原生） |
| 核心语言 | TypeScript（Node 运行时） | 纯 Java | 纯 C++20 |
| 外部进程 | 内嵌 Node 子进程与可选协议端 | 无 | 无 |
| 协议校验 | 直接消费 `@kuro-bridge/protocol` | 金样本门禁 | 金样本门禁 |

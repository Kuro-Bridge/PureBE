# 架构总览

PureBE 是面向 Minecraft 基岩版官方 BDS 原生生态的**纯 C++20 `kurobridge-ws` 服务端实现**，零 Node.js、零子进程、零 IPC。

## 模块分层

```text
core/                  kurobridge::purebe::core        协议层 + 原生 WS 服务端 + 业务运行时（零平台 API）
platforms/endstone/    kurobridge::purebe::endstone    Endstone C++ 插件薄壳（Windows / Linux）
platforms/levilamina/  kurobridge::purebe::levilamina  LeviLamina 原生 C++ Mod 薄壳（Windows MSVC）
platforms/standalone/  kurobridge::purebe::standalone  独立原生验证宿主（零外部 SDK 依赖）
tests/                 kurobridge::purebe::test        7 项 CTest 单元测试与协议金样本三件套守卫
```

### 依赖方向

- `platforms/endstone` → `core`
- `platforms/levilamina` → `core`
- `platforms/standalone` → `core`
- `tests` → `core` / `platforms/standalone`
- `core` 不依赖任何游戏服务端 SDK、平台插件头或 UI 框架，第三方依赖仅收敛于 `core/third_party/` 下的单头 `nlohmann/json`。

## `core` 内部三层

1. **`protocol/`**：
   - `ProtocolVersions`：`kurobridge-ws` 线协议版本常量、兼容性判定与金样本目录推导。
   - 完整帧模型与编解码（`frame.hpp` / `frame.cpp`）及全部 22 种协议消息体定义（`messages.hpp`），支持严格校验与容错解析。
2. **`server/`**：
   - `NativeWsServer`：基于原生 Winsock2 / POSIX socket 与自研 `ws_codec` 实现的零依赖跨平台 RFC 6455 WebSocket 服务端，负责监听、握手升级、帧收发与连接管理。
   - `PeerSession`：单连接会话状态机，处理 `hello` / `hello_ack` 握手鉴权、版本协商、心跳超时与单活会话替换。
   - `CommandOutputChunker`：命令执行结果分片器，保证大体积输出按协议约束分段回传。
   - `BusinessHooks` 与 `KbLogger`：服务端向业务层派发消息的回调契约与统一日志抽象。
3. **`business/`**：
   - JSONC 配置体系：`PureConfig`、`ConfigLoader`（含 JSONC 注释剥离与 schema 校验）、`ConfigBootstrap`（默认模板生成）、`ConfigReloadReport`（热重载差异报告）。
   - `ConfigBindingStore`：群服绑定关系与运行时状态持久化。
   - `ForwardRules`：聊天与事件双向转发规则过滤与路由决策。
   - `AdminTable`：管理员权限表与鉴权判定。
   - `MessageFormatter`：跨端消息模板占位符展开与文本格式化。
   - `WhitelistService`：白名单增删查业务封装，支持通过 `PlatformAdapter` 委托平台执行。
   - `BridgeRelay`：游戏事件上行推送与对端消息下行广播/命令分发的核心中继器。
   - `PlatformAdapter` 与 `BridgeRuntime`：平台反向能力契约与整体启停、热重载、生命周期协调器。

## 平台薄壳与验证宿主契约

所有平台薄壳（`endstone`、`levilamina`）与独立宿主（`standalone`）均通过实现 `PlatformAdapter` 与 `KbLogger` 接入 `BridgeRuntime`：

- `platform_name()`：返回平台标识（`endstone` / `levilamina` / `standalone`）。
- `run_on_main_thread(task)`：将回调安全切回宿主主线程执行。
- `broadcast_message(message)`：向游戏内广播跨服/群聊消息。
- `execute_command(command)`：以服务端控制台权限执行命令并返回输出。
- `server_version()` / `online_players()` / `server_status()`：提供版本、在线玩家与 TPS/MSPT 状态快照。
- `whitelist_add()` / `whitelist_remove()` / `whitelist_list()`：提供白名单管理能力（默认回落至控制台命令网关，平台薄壳可覆写为原生接口）。

## 测试与协议契约守卫

`tests/` 提供 7 项 CTest 测试，默认随 `core` 预设构建并离线执行：

- `test_protocol_versions`：协议版本常量与兼容范围校验。
- `test_fixtures_conformance`：覆盖 25 份 / 59 帧协议金样本，常驻执行三件套守卫（`SHA256SUMS` 逐文件哈希校验、清单与目录集合一致性校验、`ProtocolVersions` 版本到夹具目录名推导校验）。
- `test_bridge_runtime`：运行时启停、配置加载与生命周期状态校验。
- `test_ws_server`：原生 RFC 6455 握手、帧编解码、会话状态机与分片输出校验。
- `test_business`：JSONC 配置、热重载报告、绑定存储、转发规则、管理员表、消息格式化、白名单服务与中继逻辑校验。
- `test_standalone` 与 `test_standalone_cli`：独立验证宿主适配器行为与 CLI 入口校验。

## 与 `Omni` / `PureJE` 的分工

| 维度 | Omni（全量线） | PureJE（JE 纯净线） | PureBE（BE 纯净线） |
| :--- | :--- | :--- | :--- |
| 目标生态 | JE + BE 跨端 | Paper / Bungee / Velocity / Fabric / NeoForge | Endstone / LeviLamina（BDS 原生） |
| 核心语言 | TypeScript（Node 运行时） | 纯 Java | 纯 C++20 |
| 外部进程 | 内嵌 Node 子进程与可选协议端 | 无 | 无 |
| 协议校验 | 直接消费 `@kuro-bridge/protocol` | 金样本门禁 | 25 份 / 59 帧金样本三件套守卫 |

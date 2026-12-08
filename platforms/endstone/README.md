# Endstone 平台薄壳

面向 Endstone（Windows / Linux）的 C++ 插件薄壳模块。

## 职责边界

- 负责插件生命周期（`onLoad` / `onEnable` / `onDisable`）、Endstone 事件监听、命令注册、主线程任务投递与广播转发。
- 严禁在本目录内编写协议编解码、会话状态机或业务规则，全部交由 `core` 处理。

## 工具链约束

- Windows：须使用 `clang-cl`（MSVC 前端）或 MSVC，且构建类型为 `Release` 或 `RelWithDebInfo`（Endstone 头文件禁止 MSVC Debug 的 `_ITERATOR_DEBUG_LEVEL`）。
- Linux：使用系统 Clang / GCC 与 Ninja。
- 启用构建：`cmake --preset endstone && cmake --build --preset endstone`。

# LeviLamina 平台薄壳

面向 LeviLamina（BDS 原生 C++ Mod Loader）的薄壳模块。

## 职责边界

- 走 LeviLamina 原生 C++ Mod 路线，零 LSE / QuickJS / Node.js 依赖。
- 仅负责 Mod 生命周期（`load` / `enable` / `disable`）、游戏事件订阅、命令桥接与主线程调度，协议与业务逻辑全部委托给 `core`。

## 工具链约束

- 仅支持 Windows MSVC（需匹配 BDS 与 LeviLamina SDK ABI）。
- 启用构建：`cmake --preset levilamina && cmake --build --preset levilamina`。

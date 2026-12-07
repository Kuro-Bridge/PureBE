# PureBE

`Kuro-Bridge/PureBE` 是 KuroBridge 生态规划中的**纯基岩版服务端插件占位仓**。

## 定位与边界

- **定位**：面向 Minecraft 基岩版（Bedrock Edition）独立服务端（如 BDS / Endstone / LeviLamina 等生态）的原生 `kurobridge-ws` 服务端实现，对应 Java 版纯净线 `PureJE`。
- **边界**：
  - 与 `PureJE` 一致，坚持零外部 Node.js 运行时、零胶水子进程定位，直接实现 `Protocol` 仓库定义的 `kurobridge-ws` 协议并消费其金样本门禁。
  - Java 版服务端（Paper / Spigot / Folia / BungeeCord / Velocity / Fabric / NeoForge）请前往 [PureJE](https://github.com/Kuro-Bridge/PureJE)；跨端全量线请前往 [Omni](https://github.com/Kuro-Bridge/Omni)。
  - 本仓目前处于占位阶段，尚未初始化构建脚手架与源码实现。

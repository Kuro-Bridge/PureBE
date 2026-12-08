# 金样本 pin 记录

## 机制：npm 包机械刷新

本仓协议金样本来自 `@kuro-bridge/protocol`，通过 `mise run fixtures`（底层运行 `scripts/refresh-fixtures.ts`）从 npm registry 机械拉取并整体替换 `tests/fixtures/v<主.次>/`。

常规构建与 `ctest` 保持零网络离线可用；刷新为显式操作（需网络）。

## 当前对齐版本

| 项目 | 值 |
| :--- | :--- |
| 来源 | npm 包 `@kuro-bridge/protocol@1.0.0` |
| 协议版本 | `1.0.0`（对应 `ProtocolVersions::kProtocolVersion`） |
| 目标目录 | `tests/fixtures/v1.0/` |

## 同步步骤

1. 在 `Protocol` 仓完成协议发版并发布至 npm。
2. 同步更新 `core/include/kurobridge/purebe/core/protocol/protocol_versions.hpp` 中的版本常量。
3. 执行 `mise run fixtures` 刷新金样本。
4. 执行 `mise run build:quiet` 验证全部单元测试与金样本契约门禁。

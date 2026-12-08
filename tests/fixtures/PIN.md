# 金样本 pin 记录

## 机制：npm 包机械刷新

本仓协议金样本来自 `@kuro-bridge/protocol`，通过 `mise run fixtures`（底层运行 `scripts/refresh-fixtures.ts`）从 npm registry 机械拉取并整体替换 `tests/fixtures/v<主.次>/`（含 `frames/`、`handshake/`、`tolerance/` 与 `SHA256SUMS`），并清理其余陈旧 `v*` 目录。

常规构建与 `ctest` 保持 100% 离线零网络依赖；刷新为显式操作（需网络）。

## 守卫三件套（常驻门禁）

全部落在 `tests/test_fixtures_conformance.cpp`，每次 `ctest` 必跑：

1. **SUMS 逐文件哈希**：解析 `SHA256SUMS`，逐条校验文件存在且自实现 SHA-256 与清单摘要完全一致；
2. **集合一致性**：`SHA256SUMS` 清单相对路径集合 == 目录下实际 `*.json` 相对路径集合（多出/缺失均报错）；
3. **版本↔目录推导**：夹具目录名由 `ProtocolVersions::fixture_dir_name()` 机械推导（例如 `1.0.0` → `v1.0`），推导目录必须存在且即为测试消费目录。

## 当前对齐版本

| 项目 | 值 |
| :--- | :--- |
| 来源 | npm 包 `@kuro-bridge/protocol@1.0.0` |
| tarball URL | `https://registry.npmjs.org/@kuro-bridge/protocol/-/protocol-1.0.0.tgz` |
| 协议版本 | `1.0.0`（对应 `ProtocolVersions::kProtocolVersion`） |
| 目标目录 | `tests/fixtures/v1.0/`（`frames/`、`handshake/`、`tolerance/` + `SHA256SUMS`，共 25 份样本） |

## 同步步骤

1. 在 `Protocol` 仓完成协议发版并发布至 npm。
2. 同步更新 `core/include/kurobridge/purebe/core/protocol/protocol_versions.hpp` 中的版本常量。
3. 执行 `mise run fixtures` 刷新金样本。
4. 执行 `cmake --preset core && cmake --build --preset core && ctest --preset core --output-on-failure`（或 `mise run build:quiet`）验证全部单元测试与金样本契约门禁。
5. 更新本表来源登记行。

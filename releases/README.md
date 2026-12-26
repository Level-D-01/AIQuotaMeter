# 发行目录

> 各版本保留原样，当前最新为 **v0.9.1（2026-12-26）**。

## 最新版本 v0.9.1

- 烧录说明（空白新板 vs 已有兼容固件两种场景）：[v0.9.1/FLASHING.md](v0.9.1/FLASHING.md)
- 已有兼容 AIQuotaMeter 的同款板，只更新应用：`v0.9.1/AIQuotaMeter-v0.9.1-esp32s3.bin` → 写入 `0x10000`，保留 NVS 配置。
- 全新空白板/分区不确定：`v0.9.1/AIQuotaMeter-v0.9.1-esp32s3-factory.bin`（2 MB 整机）→ 写入 `0x0000`，会清空内部 NVS，需重新配网/录 Key。
- 上位机：`v0.9.1/AIQuotaKeyManager-v0.9.1.exe`；源码：`v0.9.1/AIQuotaKeyManager-v0.9.1-source.zip`；校验：`v0.9.1/SHA256SUMS.txt`。
- [v0.9.1 修复与回归报告](../docs/v0.9.1-refresh-memory-fixes.md)

历史版本目录（v0.1.0–v0.9.0）保持不修改；旧版说明仅对应当次构建。

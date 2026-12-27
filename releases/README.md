# 发行目录

> 各版本保留原样；当前最新为 **v0.10.0（2026-12-27）**。

## 最新版本 v0.10.0

- 烧录说明（空白新板 vs 已有兼容固件两种场景）：[v0.10.0/FLASHING.md](v0.10.0/FLASHING.md)
- 已有兼容 AIQuotaMeter 的同款板，只更新应用：`v0.10.0/AIQuotaMeter-v0.10.0-esp32s3.bin` → 写入 `0x10000`，保留 NVS 配置。
- 全新空白板/分区不确定：`v0.10.0/AIQuotaMeter-v0.10.0-esp32s3-factory.bin`（2 MB 整机）→ 写入 `0x0000`，会清空内部 NVS，需重新配网/录 Key；外置 TF 卡不擦除。
- 配套上位机：`v0.10.0/AIQuotaKeyManager-v0.10.0.exe`（与 v0.9.1 同一构建、字节一致；v0.10.0 固件无需改动上位机）；源码：`v0.10.0/AIQuotaKeyManager-v0.10.0-source.zip`；校验：`v0.10.0/SHA256SUMS.txt`。
- v0.10.0 重点：原始全屏相册保留；新增信息栏相册（时间/日期/星期/真实农历+温湿度+328×246 等比图区）；设置页第7项切换并掉电保存；`photo.status/config` 增加 `uiMode`。
- [v0.10.0 实现与实机验收报告](../docs/v0.10.0-dual-photo-ui.md)

## 历史版本

- [v0.9.1 烧录说明](v0.9.1/FLASHING.md) / [v0.9.1 修复与回归报告](../docs/v0.9.1-refresh-memory-fixes.md)：修复告警音频占用内部堆导致后续刷新 TLS 失败、上位机立即刷新闭包越界；包含双场景固件与烧录指南。
- v0.9.0 及更早版本目录保持不修改；旧版说明仅对应当次构建。

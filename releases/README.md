# 发行目录

> 各版本保留原样；当前最新为 **v0.11.0（2026-12-27）**。

## 最新版本 v0.11.0

- 烧录说明（空白新板 vs 已有兼容固件两种场景）：[v0.11.0/FLASHING.md](v0.11.0/FLASHING.md)
- 已有兼容 AIQuotaMeter 的同款板，只更新应用：`v0.11.0/AIQuotaMeter-v0.11.0-esp32s3.bin` → 写入 `0x10000`，保留 NVS 配置。
- 全新空白板/分区不确定：`v0.11.0/AIQuotaMeter-v0.11.0-esp32s3-factory.bin`（2 MB 整机）→ 写入 `0x0000`，会清空内部 NVS，需重新配网/录 Key；外置 TF 卡不擦除。
- 配套上位机：`v0.11.0/AIQuotaKeyManager-v0.11.0.exe`（未改动，与 v0.9.1/v0.10.0 字节一致）；源码：`v0.11.0/AIQuotaKeyManager-v0.11.0-source.zip`；校验：`v0.11.0/SHA256SUMS.txt`。
- v0.11.0 重点：信息栏相册重设计——大时钟居左居中、日期/农历右对齐、左栏改为温度/湿度/电量/WiFi RSSI/相册序号的状态图标+数值；右侧相册区、全屏原模式、设置切换与协议不变。
- [v0.11.0 实现与实机验收报告](../docs/v0.11.0-info-bar-redesign.md)

## 历史版本

- [v0.10.0 烧录说明](v0.10.0/FLASHING.md) / [v0.10.0 双相册 UI 报告](../docs/v0.10.0-dual-photo-ui.md)：首次新增信息栏相册、真实农历与设置页第 7 项切换。
- [v0.9.1 烧录说明](v0.9.1/FLASHING.md) / [v0.9.1 修复与回归报告](../docs/v0.9.1-refresh-memory-fixes.md)：告警音频内部堆与上位机立即刷新修复。
- v0.9.0 及更早版本目录保持不修改；旧版说明仅对应当次构建。

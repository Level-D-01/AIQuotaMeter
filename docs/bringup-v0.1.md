# v0.1.0 工程底座 · 实测与边界记录

> 历史基线：这是 **v0.1.0** 的初始工程记录。其中串口主机反压会让主循环卡顿的问题已在 **v0.1.1** 修复；修复根因、对照数据与新产物指纹见 [serial-backpressure-fix-v0.1.1.md](serial-backpressure-fix-v0.1.1.md)。

- 日期：2026-12-18 晚至 2026-12-19 凌晨（Asia/Shanghai）
- 硬件：Waveshare ESP32-S3-RLCD-4.2，ESP32-S3-WROOM-1-N16R8，16 MB Flash / 8 MB PSRAM
- 环境：Arduino CLI 1.6.0（随 Arduino IDE 2.3.11）、esp32 core 3.3.12-cn、LVGL 9.3.0、SensorLib 0.3.1
- 方式：修改/新增的是工作区内 `AIQuotaMeter` 工程；使用纯 ASCII 临时构建目录 `%TEMP%\aiquota_meter_build`，经 COM3 上传。未改全局库配置。

## 1. 构建和烧录

| 项目 | 结果 |
|---|---|
| 编译（最终源码） | 成功；`Sketch uses 1401211 bytes (44%)`，`Global variables use 132656 bytes (40%)` |
| 链接器提示 | 仅 ESP-IDF 预编译对象的 `.note.GNU-stack` 弃用提示和 `_floatdidf` 警告，无本项目编译/链接错误 |
| 上传 | esptool 写入、verify 哈希通过，板卡硬复位启动 |
| 最终 bin | `releases/v0.1.0/AIQuotaMeter-v0.1.0-esp32s3.bin`；字节数和 SHA-256 见本节末尾 |

构建时先遇到一个工具链路径问题：把 `--build-path` 指到中文工程目录下时，最终链接步骤无法打开含中文的 `.elf` 路径；改用 ASCII 的 `%TEMP%\aiquota_meter_build` 后成功。IDE 默认临时构建路径在 ASCII 用户目录下；源码目录本身含中文不影响编译。

## 2. 实机运行证据

### 2.1 启动与显示底座

- 串口 115200；启动横幅：`AIQuotaMeter v0.1 foundation | reset=11 | chip=ESP32-S3 rev=2 | cores=2`，`flash=16 MB psram=8 MB`。
- `board=1 panel=1 te=58 ms`：ST7305 初始化成功，TE 上升沿周期实测 **58 ms（约 17.2 Hz）**；启动和心跳中未出现 DMA/TE 超时。
- 最终启动内存（UI 初始化后、netTask 创建前）：`freeHeap=204536 internalFree=204536 psramFree=8368952`；netTask 创建后空闲 heap 约 185,172 B。
- 在 RTC 有效时连续 10 s 心跳 `frames` 增加约 12（1 Hz 时间刷新 + 少量收尾刷新），`skipped=0`。窗口结束关闭 Wi-Fi 后空闲 heap 恢复到约 185 kB。
- 连接假 Wi-Fi 的窗口内 heap 最低观测约 142 kB（含 WiFi 栈）；真实 TLS 峰值**尚未测**。
- 串口只证明传输/同步成功；**没有相机或面板读回做光学验收**。

### 2.2 从实机回读的 UI

`snapshot` 命令从固件内存直接输出 LVGL 的 I1 帧缓冲（15000 字节 → 235 行 hex，完整收到 `AQMFRAME1…AQMEND`），还原为 [ui-snapshot-v0.1.png](ui-snapshot-v0.1.png)。

![实际固件帧缓冲的 400×300 图像](ui-snapshot-v0.1.png)

- 画面：七段 `00:02:54`（当时 RTC 本地时间）、`2026-12-19` / `SAT`、`T 32.0 C`、`RH 24 %`、`WIFI OFF BAT ~32%`；DeepSeek 卡聚焦（3 px 边框），两张卡均为 `NOT CONFIGURED`。
- 这是实际固件内存的像素回读，不是另画的 mockup；它验证了软件排版/文本/段码。不能替代反射屏实物观感确认。
- 回读发现并修正了一处 UI 缺陷：七段字符间距和段内间隙共用同一变量(4 px)，笔画被挤窄；将段内间隙改为 2 px 后，数字字形正常。
- 回读文件仅用于诊断，不保存 API Key/余额。

### 2.3 时钟与传感器

| 测试 | 观察 | 结论/限制 |
|---|---|---|
| 启动旧 RTC | 原始 RTC 给过 `2025-09-11`；固件按最低合理年份拒绝，显示 `--:--:--` | 不把旧测试固件留下的时间/失效时间当当前时间；有效的正路径随后单独验证 |
| USB `time <epoch>` bring-up | `RTC clock set from USB=1`，随后 `[clock] RTC valid: 2026-12-18 16:02:53 UTC`，帧回读显示 `2026-12-19 00:02:54` 本地时间 | PCF85063 写入/读取、UTC→本地 UTC+8 路径有效；**这不是 SNTP** |
| RTC 复位保持 | 上传复位后仍读出有效 2026-12-18 16:02:53 UTC | 主电源/RTC 在复位周期内保留时钟；备用电池掉电保持未验证 |
| SHTC3 | 启动约 31.8–32.0 °C、RH 23.5–24.3 %；每 5 s 读一次 | 原始换算未扣 `−4 °C`（官方示例的固定偏移未实测，不能盲套）；高读数可能含板载/USB 自热，需参考表校准 |
| 电池 ADC | 3.66–3.75 V，曲线估算约 20–35 %；随插 USB 供电时间变化 | 仅静置电压近似，无库仑计；充电/负载下粗略；不显示“充电中”。修复了初版把 3.70 V 误算成 100% 的单位错误 |
| 解析自测 | `[selftest] balance parsers: 8 passed, 0 failed` | 覆盖 DeepSeek 正常/不可用/多币种、xixiapi remaining/quota/无效/缺字段/坏 JSON；**不证明真实 API 成功** |

### 2.4 串口配置、NVS、网络任务

- 使用 **明显无效的测试 Wi-Fi** `NoSuchNetwork-AIQM-Test` 测试；没有读取或使用用户的真实 Wi-Fi。
- 串口写入后：`[cfg] Wi-Fi saved; credentials are masked`；网络任务重载并尝试连接，约 20 s 后 `[net] Wi-Fi connect timeout status=1`（WL_NO_SSID_AVAIL），随后 `wifi configured=1 connected=0`，无崩溃。
- 复位后仍显示 `[net] config loaded: wifi=1`，证明设置跨重启留在 NVS。
- 随后 `clear wifi`、复位/运行日志和 `status` 确认 `wifi=UNSET deepseek=UNSET xixiapi=UNSET`；没有保留测试值。
- 用明显无效的占位文本测试 `key deepseek …`：`status` 只显示 `deepseek=SET`，不输出内容；`clear key deepseek` 后恢复 UNSET。该占位值不是真实 Key，未触发任何云端请求。
- 在带 DTR/RTS 的补充 PowerShell 脚本里曾把板卡带入 ROM 下载模式；去掉两者后串口读写正常，随后重新上传恢复。此点已写进 README。
- **未测试**：真实 Wi-Fi 关联、DHCP/DNS、SNTP、带 CA 校验的 TLS GET、真实余额的值/单位、长时重试/429。软件路径和解析器已编译及自测；真实网络验证需要用户执行配置。

## 3. 实机发现并已处理的工程问题

1. 电池电压曲线表误用 10 倍单位：3.655 V 显示 100% → 改成 4200…3000 mV，实测 3.66 V≈20%、3.70 V≈25–27%。
2. 旧 RTC 里仍有 2025 年的值且 OS 标志不一定能说明它旧；增加最低合理年份 2026，当前先用 USB 校时验证，之后由 SNTP 写 UTC 替换。
3. `--build-path` 在中文路径下链接失败 → ASCII 临时目录。
4. 七段内部间隙与字间距混用导致数字笔画过窄 → 从实际帧回读发现，拆成 2 px / 4 px。
5. 串口脚本同时拉 DTR/RTS 会进 ROM → 普通读取/写入不驱动它们，重新上传可恢复。
6. 初版首次电池采样被周期门跳过 → 首次立即采样，之后 15 s 周期。
7. 参考项目的 `Shtc3Port` 固定减 4 ℃，不照搬；网络/UI 不把旧值清零，只改变新鲜度/错误状态。

## 4. 当前限制与下一轮入口

- **视觉/输入**：需要在实物上看屏幕并实际按 BOOT/KEY；代码路径有串口日志和帧缓冲证据，但物理键未由自动化按下。
- **功耗**：当前为全速运行版本，无 light sleep/实测电流/续航；下一步 M1 功耗记录和静态 LPM 尝试。
- **OTA**：未实现；仍为现有双槽分区，后续按 v1.1 M6 做签名与回滚。
- **详情/设置页、中文字体、余额两位小数以外的排版**：未实现；当前金额源数据按 2 位小数归一后显示为 16 px 文本。
- **联网必须由用户配置**：真实 Wi-Fi 与 API Key 应通过 USB 写入；验证 xixiapi 时用真实 Key 做一次只读 `GET /v1/usage`，不要贴进聊天或日志。未授权之前不读取 CC Switch 的真实密钥发请求。

## 5. 最终产物指纹

- 文件：[AIQuotaMeter-v0.1.0-esp32s3.bin](../releases/v0.1.0/AIQuotaMeter-v0.1.0-esp32s3.bin)
- 二进制字节数：**1,401,360**
- SHA-256：`485FBA0DECFB075B3DFC5FDAFE8D04A2C6EC866048D28320B651DA66BABE17C6`
- 该最终产物已上传到开发板，esptool verify 通过；最终 `status` 为三 UNSET，串口心跳 RTC=valid、frames 每秒推进、free heap 185,172 B。

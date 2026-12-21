# P1 实机联网验证记录 · v0.1.2

- 日期：2026-12-19
- 板子：ESP32-S3-RLCD-4.2，烧录版本 **v0.1.2**
- 网络：本机已保存的 2.4 GHz Wi-Fi（SSID/密码来自本机配置，未写入本文档）；实测关联成功、DHCP 获得地址，RSSI 约 −53 dBm。
- 凭据来源：xixiapi 使用本机 CC Switch 中 `codex` 应用的 xixiapi 条目（带已启用用量脚本的那一条）；DeepSeek 使用你在 `API Key\Deepseek AIQuotaMeter API key.txt` 指定的官方 Key。两者都只写入板内 NVS，未写入本文档或凭证日志。

## 1. 真实 Wi-Fi 与 SNTP

已验证：

- `[net] Wi-Fi connected ... rssi=-53`，说明 STA、DHCP、DNS 可用。
- 先用 USB `time 1767225600` 把 RTC 故意设成 **2026-01-01 00:00 UTC**；配置 Wi-Fi 后：

```text
[net] Wi-Fi connected: <已获得地址> rssi=-53
[net] SNTP synced epoch=1797657160
[net-event] time sync epoch=1797657160 RTC write=1
```

SNTP 得到的当前 UTC 覆盖了故意设旧的 RTC；随后帧回读显示 `2026-12-19` 与正确的本地时间/星期（UTC+8）。RTC 读回、时间事件与 UI 更新三条路径都实际走通。
- 网络窗口结束会 `WiFi.disconnect(true); WiFi.mode(WIFI_OFF)`；之后心跳 `wifiUp=0`、`WIFI READY`，按 15 分钟周期等下次计划。
- 进网窗口期间空闲 heap 约 165.5 kB（UI+netTask 空闲时约 185 kB）；在一次 TLS+心跳截图中最低观测约 140.5 kB，窗口结束后回到 165.5 kB。这不是完整峰值追踪，但显示没有 OOM/崩溃。

## 2. xixiapi：从传输失败到真实余额

### 2.1 第一尝试：TLS 握手失败

只嵌 GlobalSign ECC Root CA - R4 时，板端日志：

```text
[net] GET transport error -1
[net] xixiapi failed state=7; retry in 60s
```

对照：从 PC 以该根证书单独校验 `xixiapi.io` 得 `CERTIFICATE_VERIFY_FAILED / unable to get local issuer certificate`；把 TLS 链上的 **WE1（Google Trust Services）中间证书 + GlobalSign ECC Root CA - R4** 一起作为信任包，Python/PC 校验通过。

v0.1.2 将服务器实际链中的 WE1 中间证书（有效期至 **2029-02-20**）加入 `trust_roots.h` 的 `kXixiapi`，并把 TLS handshake timeout 明确为 8 s。随后板端真实 GET 成功。中间证书会轮换，生产前需更新并测试信任包；不能以 `setInsecure()` 代替校验。

### 2.2 真实 GET 响应

同一凭据从 PC 读取 `GET https://xixiapi.io/v1/usage`：HTTP 200，549 字节，关键字段：

```json
{
  "mode": "unrestricted",
  "isValid": true,
  "planName": "钱包余额",
  "unit": "USD",
  "remaining": 14.995004,
  "balance": 14.995004,
  "daily_usage": { },
  "usage": { }
}
```

（`daily_usage`/`usage` 实际含更多用量统计，本文只留结构，省略与余额无关的值。不保存 Key。）`remaining` 是 JSON 数字，且观察到 **6–7 位小数**（例如后续 PC 查询为 14.8092749）。解析器改为 64 位微单位、最多 6 位小数显示并四舍五入；不能再用 `%.2f` 把 14.995004 变成 15.00。

口径结论：

- 主界面只取 `remaining`（回退 `quota.remaining` → `balance`）；`unit` 才是币种，本次为 **USD**，不能默认人民币符号。
- `isValid=true`；计划名“钱包余额”，不是订阅套餐剩余。
- UI 实测帧回读显示 `USD 14.821563`、`UPDATED 13:26`、`WIFI READY`（[第一次截图](p1-xixiapi-live-2026-12-19.png)）；同一时段 PC 查询 `14.8092749`，之后 v0.1.2 屏显 `USD 14.726625`，PC 紧接 `14.7141569`。余额在测试期间持续下降，量级和币种一致，说明屏上是实际变化的账户钱包值而非 mock。
- v0.1.2 最终帧：[p1-xixiapi-live-v0.1.2.png](p1-xixiapi-live-v0.1.2.png)。
- 该实测响应已精简约化后加入 `tests/fixtures/xixiapi_usage_observed_subset_2026-12-19.json`，并加入启动自测。现在 `[selftest] balance parsers: 9 passed, 0 failed`。

### 2.3 计时与 UI 回归

真实网络窗口期间（TLS/SNTP）心跳 `loopMax` 实测约 130–175 ms，未再出现 v0.1.0 的秒级跳失；帧计数跟随 `t` 每秒增长，`skipped=0`。TLS 成功后 UI 保持 `FRESH` 状态，重启前会继续显示，掉电缓存也由 NVS 保存。

## 3. DeepSeek 官方 API：真实余额已通过

你提供本机 `API Key\Deepseek AIQuotaMeter API key.txt` 后，PC 先以该 Key 请求 `GET https://api.deepseek.com/user/balance` 得 HTTP 200：

```json
{
  "is_available": true,
  "balance_infos": [
    {
      "currency": "CNY",
      "total_balance": "7.08",
      "granted_balance": "0.00",
      "topped_up_balance": "7.08"
    }
  ]
}
```

随后通过 USB 写入真实 DeepSeek Key，设备真实 HTTPS 日志：

```text
[cfg] deepseek key saved
[net] DeepSeek refreshed in 495ms: state=Fresh usable=1
```

最终帧回读显示 `CNY 7.08`、`UPDATED 13:53`（[双余额真实截图](p1-both-balances-live-2026-12-19.png)），与 PC 同时刻的 `total_balance=7.08, currency=CNY, is_available=true` 一致。主卡不把 granted/topped-up 合计显示错；总额即 7.08。

在拿到真实 Key 前还用**故意无效的占位 Key** 验证过异常路径（随后清除）：

```text
[net] GET HTTP 401
[net] DeepSeek authentication failed; automatic polling paused until credentials change/manual retry
[heartbeat-io] ... dsState=5 ...
```

这说明官方端点 DNS/TLS/HTTP 路径可达、HTTP 401 的分类和暂停自动重试生效。之后已清除占位 Key，再写入真实 Key，当前 `deepseek=SET`。实屏同时显示 DeepSeek `CNY 7.08`、xixiapi `USD 14.546755` 和更新时间 13:53（xixiapi 稍后 PC 查询为 14.53392806，账户在用所以继续下降；DeepSeek 同期仍为 7.08）。

## 4. 产物与当前板状态

- 版本：**v0.1.2**
- 编译：`Sketch uses 1,403,747 bytes (44%)`，全局变量 `132,664 bytes (40%)`
- 二进制：[AIQuotaMeter-v0.1.2-esp32s3.bin](../releases/v0.1.2/AIQuotaMeter-v0.1.2-esp32s3.bin)，**1,403,888 B**，SHA-256 `E03E9DE611465B0655E87CFDFD608F070127CC4A9784343A56A49C4B74CF8691`
- 板内配置（脱敏）：`wifi=SET deepseek=SET xixiapi=SET poll=900s`
- 已写入真实 Wi-Fi、DeepSeek 官方 Key 与 CC Switch `codex` xixiapi Key 到板内 NVS；文档/源码中没有明文和明文日志。
- **P1 两路真实余额/SNTP 验收已完成**。15 分钟自动周期、重启/在线断网缓存、xixiapi 401 已随后在 [v0.2.0 边界记录](v0.2-ui-and-boundaries.md) 完成回归；仍待后续：429/5xx 真实退避注入、功耗/续航、P2 其余页面与 OTA。

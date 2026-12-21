# v0.1.1：USB CDC 串口反压导致时间卡顿的修复记录

- 日期：2026-12-19
- 版本：v0.1.0（复现）→ v0.1.1（修复 + 回归）
- 现象：USB 数据线接到主机、端口已枚举但串口助手没有读取时，秒显示会停数秒再一下跳过去；主动打开串口助手读取、拔掉 USB 线或接纯充电器时正常。

## 根因

是 **Arduino-ESP32 HWCDC 的串口发送阻塞了主循环**，不是 RTC 或 ST7305 时钟。

- 板卡用硬件 USB-Serial/JTAG，Arduino 的 `Serial` 是 `HWCDC`（不是 UART0 的 `HardwareSerial`）。
- 本机 esp32 core 3.3.12-cn 的 `cores/esp32/HWCDC.cpp`：`HWCDC::begin()` 的 TX ring 默认只有 **256 B**，`tx_timeout_ms` 默认 **100 ms**；`HWCDC::write()` 在 CDC 已枚举、主机却不读时，会在 ring 满后用 `xRingbufferSend(...,100ms)` 等空间，最多允许连续超时 20 次（约 2 秒/次调用；一个大字符串分多块时更久）。
- 我们的主循环每 5 秒打印环境值、每 10 秒打印两行心跳，网络任务也会打印。串口助手读得慢/没读时，主机 IN 端不取数据 → 设备 TX ring 最终满 → `Serial.printf` 卡住主循环；等串口助手重新读取后，阻塞解除，`millis()` 已经走过几十秒，时间便直接跳到当前。
- USB 拔出或插纯充电器时，CDC 没有连接，HWCDC 走 `isCDC_Connected()==false` 的快速丢弃/覆盖路径而不等主机，所以正常；串口助手持续读取时 ring 不会满，也正常。这三个现象都与该根因一致。

复现点：`AIQuotaMeter.ino` 旧版主循环里有 `Serial.printf("[env]...")`、`Serial.printf("[heartbeat]...")`，`hwcdc` 的阻塞发生在这些调用里；没有调用 `Serial.flush()`。

## 修复前复现（v0.1.0）

测试方法（已整理为 [tools/repro_serial_backpressure.ps1](../tools/repro_serial_backpressure.ps1)）：打开 COM3，以 15 ms 间隔发送 `status` **30 秒且完全不读取**，之后开始读 25 秒。它比“只打开不读”更快填满 256 B TX ring（主机侧缓存约 12 KB）。

v0.1.0 的关键心跳（`t=` 是设备 `millis()/1000`，`frames=` 是实际发出的 LVGL 帧数）：

```text
[heartbeat] t=31s ... frames=31(+11) skipped=0 ...
[heartbeat] t=86s ... frames=54(+6) skipped=0 ...
[heartbeat] t=96s ... frames=64(+10) skipped=0 ...
[heartbeat] t=106s ... frames=75(+11) skipped=0 ...
```

`t` 从 31 s 跳到 86 s（55 s 过去），但 `frames` 只从 31 到 54（+23），约 32 s 没有画面刷新。主循环被串口写阻塞，正对应肉眼看到的“秒停好几秒然后恢复”。一旦主机重新读，阻塞才解除，因此之后又恢复正常。

## 修改（v0.1.1）

1. `AIQuotaMeter.ino::setup()`：`Serial.begin(115200); Serial.setTxTimeoutMs(0);`。TX ring 满时 HWCDC 立即走短写返回而不是等待；普通调试日志可以丢，但任何串口输出都不再能冻住 UI/计时。这个设置在任何 Serial 日志之前执行。
2. `serial_console.cpp`：显式诊断命令 `snapshot` 的 30 KB 输出改用 `writePaced()`：每次最多 256 B，仅在成功写入时重置进度，连续 1.5 s 无法推进就中止；它不会无限等待主机。只有操作者发 `snapshot` 时才会运行这个分块循环。
3. 心跳新增 `loopMax=...ms`（两心跳间主循环单次迭代的最大间隔）；启动打印由 `v0.1 foundation` 改为 `v0.1.1`。用于以后自动发现同类回归。
4. 没有改 RTC 计时、LVGL 时基、ST7305 刷新或传感器路径。

## 修复后回归（v0.1.1）

同一脚本、同一 30 s 不读 + 25 s 回读：

```text
[heartbeat] t=40s ... frames=48(+11) loopMax=130ms skipped=0
[heartbeat] t=60s ... frames=68(+10) loopMax=137ms skipped=0
[heartbeat] t=90s ... frames=101(+11) loopMax=140ms skipped=0
[heartbeat] t=100s ... frames=112(+10) loopMax=130ms skipped=0
```

- `t` 与 `frames` 一起连续前进：t=60→90→100 时 frames=68→101→112，约每秒一帧，没有旧版“时间跳 55 秒但帧只多 23”的缺口。启动时多出的几帧是入场动画/首次绘画。
- `loopMax` 在 30 s 主机完全不读的区间仍只有 **130–140 ms**（此前正常直读时约 130–154 ms，主要是等 TE 和整帧刷新），没有任何秒级卡顿。
- 这期间有些心跳日志行本身被丢弃了（TX ring 满后的预期行为）；丢失的是 **日志**，不是秒。判据看 `t` 与 `frames` 对应而非每行日志都在。
- 回归后 `status`：`wifi=UNSET deepseek=UNSET xixiapi=UNSET poll=900s`；没有写入真实凭据。
- 显式 `snapshot` 仍能完整回读 15,000 B（30000 hex，235 行，最后一行 48 hex）；v0.1.1 回读图 [ui-snapshot-v0.1.1.png](ui-snapshot-v0.1.1.png)。
- 重新启动后解析器仍 `8 passed, 0 failed`，面板 `te=58 ms`，RTC 有效，正常运行日志继续。

## v0.1.1 产物

- 二进制：[AIQuotaMeter-v0.1.1-esp32s3.bin](../releases/v0.1.1/AIQuotaMeter-v0.1.1-esp32s3.bin)
- 大小：**1,401,584 B**（编译摘要 `Sketch uses 1,401,431 bytes (44%)`，全局 `132,664 bytes (40%)`）
- SHA-256：`306535C948A39D294E734907BACFE1F4057A469B64E01EAB59E85F790A64ECEE`
- 已上传、esptool verify 通过，板卡运行；本轮没有修改用户真实 Wi-Fi/API Key。

## 仍需注意

- 打开主机串口/Arduino Serial Monitor 可能因驱动/DTR 让板卡复位，这是 USB CDC 的常见行为，不是此 bug。测试中要避免手工同时驱动 DTR/RTS 进 ROM 下载模式。
- 本修复不改变真实 Wi-Fi/SNTP/HTTPS/OTA 尚未验证的事实；它是显示计时可靠性的修复。实际使用仍建议打开串口助手做观察，也可在完全关闭串口助手时正常走时。

复现/回归脚本（修改 COM 号用 `-Port`）：

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\repro_serial_backpressure.ps1 -Port COM3 -FloodSeconds 30 -ReadSeconds 25
```

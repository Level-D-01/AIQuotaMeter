# AIQuotaMeter v0.11.0 — ESP32-S3 烧录说明

适用硬件：**Waveshare ESP32-S3-RLCD-4.2**（ESP32-S3-WROOM-1-N16R8，16 MB Flash、8 MB OPI PSRAM，400×300 ST7305 单色屏）。不要刷到引脚、Flash 容量或屏幕不同的其他开发板。

本目录提供两种用途不同的固件，先按设备情况选择：

| 场景 | 使用文件 | 大小 | 烧录起始地址 | 会改动什么 |
|---|---|---:|---:|---|
| **A. 已有兼容 AIQuotaMeter 固件的同款板** | `AIQuotaMeter-v0.11.0-esp32s3.bin`（app-only 应用镜像） | 1,802,224 B | **`0x10000`** | 只覆盖 app0；保留内部 NVS 的 WiFi、API Key、账号、守护规则、缓存与日志 |
| **B. 全新空白板 / 分区表不确定 / 旧固件不兼容** | `AIQuotaMeter-v0.11.0-esp32s3-factory.bin`（factory 整机镜像） | 2,097,152 B | **`0x0000`** | 初始化 bootloader、分区表、otadata、app0；**覆盖内部 NVS**，需重新配网和录入凭据；不改外置 TF 卡 |

也可使用配套 [AIQuotaKeyManager-v0.11.0.exe](AIQuotaKeyManager-v0.11.0.exe)（与 v0.9.1 上位机为同一构建、字节一致，v0.11.0 无需改动上位机；相册 UI 在设备设置页切换）；校验值见 [SHA256SUMS.txt](SHA256SUMS.txt)。

## 1. 镜像来源与边界

- **`AIQuotaMeter-v0.11.0-esp32s3.bin`**：Arduino-ESP32 编译生成的 app 镜像，版本 v0.11.0。**不含 bootloader、分区表和 boot_app0**；不能单独烧录空白板，也不能当整机镜像写到 `0x0000`。
- **`AIQuotaMeter-v0.11.0-esp32s3-factory.bin`**：由本次构建的四个同源产物按官方 Arduino 上传布局拼装并填充 `0xFF` 到 2 MB：

  | 段 | 文件来源 | 偏移 | 长度 |
  |---|---|---:|---:|
  | bootloader | AIQuotaMeter.ino.bootloader.bin | `0x0000` | 19,968 B |
  | 分区表 | AIQuotaMeter.ino.partitions.bin | `0x8000` | 3,072 B |
  | boot_app0 | boot_app0.bin | `0xE000` | 8,192 B |
  | 应用 app0 | AIQuotaMeter.ino.bin（与场景 A 相同） | `0x10000` | 1,802,224 B |

  生成结果与 Arduino 构建目录里的 16 MB `AIQuotaMeter.ino.merged.bin` 的前 2,097,152 字节**逐字节一致**（之后为 `0xFF` 未用内部空间）；分区表仍为 3 MB app/9 MB FATFS（16 MB 配置），app0 `0x10000`、app1 `0x310000`、otadata `0xE000`、NVS `0x9000`。整机镜像包含 bootloader/分区表，可给空白同款板使用。
- 全片擦除/整机镜像会清掉内部 NVS：原设备上的 WiFi 密码、API Key、账号绑定、守护规则、余额缓存会丢失，需要重新配置。**外置 TF 卡（相框、历史日志）不在此次内部 Flash 写入范围，不会被擦除**；新板请另备 FAT32 TF 卡。
- 场景 A 只更新 app，保留账号/配置；如果目标板从未运行过 AIQuotaMeter、曾被改过分区表，或不确定其 bootloader 是否兼容，请使用场景 B（会清配置）。
- 固件 Web 配网/账号 Key 都不包含在 bin 中；烧录文件本身不含 WiFi 密码或 API Key。

## 2. 使用 Espressif Flash Download Tool（Windows 图形工具）

官方工具下载页：<https://www.espressif.com/en/support/download/other-tools>（下载 *Flash Download Tool*，以实际版本界面字段为准）。

1. 关闭 `AIQuotaKeyManager.exe`、Arduino IDE 串口监视器、其他串口助手，确保没有程序占用 COM 口。
2. 解压并运行 `flash_download_tool.exe`；**ChipType 选 `ESP32-S3`**（不是 ESP32/ESP32-S2/C3），选择 **Develop** / **SPIDownload**。
3. 设置烧录参数：

   | 项目 | 建议值 |
   |---|---|
   | COM | 在设备管理器确认的端口，如 `COM3` |
   | BAUD | `921600`；失败可降为 `460800` 或 `115200` |
   | Flash Size | **16MB** |
   | SPI Speed | **80MHz** |
   | SPI Mode | **QIO**（Arduino 构建 FQBN 为 `FlashMode=qio`） |

4. 进入下载模式：先按住板上的 **BOOT** 键，再重新插拔 USB/上电；约 1 秒后松开 BOOT。若已经上电，则按住 BOOT 同时重新插拔 USB。任一下载软件都必须先释放串口。
5. 在文件行的 `...` 选择镜像并填写地址，**只勾选需要的那一行**：
   - **场景 A**：选择 `AIQuotaMeter-v0.11.0-esp32s3.bin`，地址 **`0x10000`**。
   - **场景 B**：选择 `AIQuotaMeter-v0.11.0-esp32s3-factory.bin`，地址 **`0x0000`**。
   - 不要同时勾选两个镜像；场景 B 不要再追加 app-only bin。
6. 点击 **START**，等待写入/校验进度结束并出现 **FINISH**；失败时保留日志与错误信息。成功后断开工具连接，重新上电（不要一直按住 BOOT）。
7. 串口 115200 应看到 `AIQuotaMeter v0.11.0` 启动日志；然后用 [AIQuotaKeyManager-v0.11.0.exe](AIQuotaKeyManager-v0.11.0.exe) 连接配置。

### 找不到端口 / 无法同步

- 确认用带数据传输的 USB 线；换一个 USB 口；关闭占用 COM 的软件；确认选择 **ESP32-S3**。
- 按住 **BOOT** 重新上电并保持到工具开始连接；工具无自动复位时，先点击 START 再让板子重新上电。
- 降低 BAUD；检查设备管理器的 COM 号并重新选择；如芯片此前被加密/安全锁定，本增量镜像无法解锁。
- Download Tool 的“EraseFlash”/整片擦除选项不是必需的；不确定分区时直接用场景 B 的 factory 镜像。

## 3. 备选：esptool 命令行

若电脑安装了 Espressif `esptool`（命令名以本机安装为准，如 `esptool.py` 或 `python -m esptool`）：

```powershell
# 场景 A：已有兼容固件，仅更新 app（COM3 按实际端口替换）
esptool --chip esp32s3 -p COM3 -b 921600 write_flash --flash_mode qio --flash_size 16MB 0x10000 AIQuotaMeter-v0.11.0-esp32s3.bin

# 场景 B：空白/不确定，刷 factory 整机镜像到 0x0
esptool --chip esp32s3 -p COM3 -b 921600 write_flash --flash_mode qio --flash_size 16MB 0x0000 AIQuotaMeter-v0.11.0-esp32s3-factory.bin
```

esptool 成功应看到写入与 hash 校验通过；不要只凭进程退出码判断。若只给 Download Tool 操作，可忽略本节。

## 4. 烧录后检查

1. 上电后串口应输出 `AIQuotaMeter v0.11.0`、解析器自检 9/9、`ES8311 ready (output-only...)`。
2. 连接上位机显示 `已连接 · v0.11.0`。
3. 场景 A：原账号绑定/余额缓存/守护规则应保留；设备刷新后两路余额为 Fresh。
4. 场景 B：打开 WiFi 配网连接 2.4GHz 网络；主窗口新增账号（先准备有效 API Key）、绑定左右卡并刷新；浏览器/电脑端不要找设备请求密钥。
5. 在 Dashboard/详情页查看两路余额和状态；v0.11.0 信息栏相册采用左侧大时钟、右侧日期/农历与左侧五组图标化数值（温度/湿度/电量/WiFi RSSI/相册序号）。在设置页选择第7项“相册 UI”并按 BOOT 切换，再选择第6项“单色相框”并按 BOOT 进入相册。从 v0.10.0 仅更新应用（场景 A）时保留现有 NVS（含信息栏 UI 模式、轮播、语言）；从 v0.9.1 或更早更新时新项默认“全屏相册”。

## 5. 固件哈希

```text
f35011cc6a7db0ceb7b739a051fb7f63f27ae61b19c66d20b6925c1574bbc0e7  AIQuotaMeter-v0.11.0-esp32s3.bin          (app-only, 1,802,224 B)
bee240a1302fde1a52b8a64779e3ca43e8bc12cb5a074987c7e7695a9f69dbec  AIQuotaMeter-v0.11.0-esp32s3-factory.bin  (factory, 2,097,152 B)
```

机器可读校验见 [SHA256SUMS.txt](SHA256SUMS.txt)。

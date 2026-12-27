# AIQuotaMeter

**ESP32-S3 单色桌面仪表 · DeepSeek / xixiapi 多账号余额 · 余额守护与本地告警 · 单色相框 · SD 卡文件管理 · WiFi 配网**

AIQuotaMeter 是运行在 **Waveshare ESP32-S3-RLCD-4.2** 开发板上的一套离线桌面信息终端。它用一块 400×300 的反射式 1-bit 单色屏显示时间、日期、温湿度、电池估算和两家 AI 服务的剩余余额，并把环境采样和事件记录写入 TF 卡。设备本身联网、解析余额；Windows 电脑只在需要时通过 USB 串口进行账号、相框、文件、WiFi 和余额告警规则的配置管理。

当前版本：**v0.11.0**。

| 实机 Dashboard | Windows 管理上位机 |
|---|---|
| ![Dashboard](docs/v0.7.0-dashboard.png) | ![Host](docs/v0.8.1-host-main.png) |

| 单色相框主界面 | WiFi 快速配网（真实 SSID/IP 已脱敏） |
|---|---|
| ![Photo frame](docs/v0.8.0-photo-scenic.png) | ![WiFi provisioning](docs/v0.8.1-wifi-success.png) |

| 实机低余额守护界面 | 余额守护窗口（趋势为 QA 合成样本） |
|---|---|
| ![Device guard](docs/v0.9.0-device-low-balance.png) | ![Guard host](docs/v0.9.0-guard-trend-qa.png) |

| 信息栏相册（v0.11.0 重设计） | 设置页第7项：相册 UI |
|---|---|
| ![Info-bar album](docs/v0.11.0-info-album-zh.png) | ![Settings Photo UI](docs/v0.11.0-settings-photo-ui-zh.png) |

> 截图来自实机 I1 帧缓冲回读或 Windows 实际窗口。余额守护趋势截图使用 RAM QA 合成样本验证，不代表实际消费预测。完整版本记录与验证数据见 [CHANGELOG.md](CHANGELOG.md) 和 [docs](docs)。

## 功能概览

- **余额守护与本地告警（v0.9.0；v0.9.1 修复刷新稳定性）**：设备按账号规则监测低余额、预计可用不足、鉴权失败、账号不可用与数据过期；通过板载 ES8311+扬声器发出四类短提示音（仅输出、不用麦克风），默认自动发声关闭。支持阈值回差、静音时段、重复提醒、任意键/上位机确认、重启保持确认状态；屏幕卡片/详情显示告警与趋势估算。
- **桌面仪表**：400×300、1-bit 反射式单色显示；七段数字时钟、日期/星期、实时温湿度、电池电压估算；两张大号余额卡。
- **余额详情**：DeepSeek 与 xixiapi 独立详情页，显示原始金额精度、来源地址、更新时间和缓存/鉴权失败状态。
- **多账号 Profile**：设备最多保存 16 个 DeepSeek / xixiapi 账号（独立 Key、别名、最近成功缓存）。左右两张余额卡可以绑定任意账号，支持交叉绑定、重命名、换 Key 和删除。
- **双相册 UI（v0.10.0 新增；v0.11.0 信息栏重设计）**：与 Dashboard 同级的顶层相册同时保留两种显示模式。**全屏相册**（默认，原 400×300 1-bit 直接屏显逐像素保留）与**信息栏相册**（顶部大时钟居左居中、日期/星期与真实农历原比例右对齐；左侧五组图标+数值：温度、湿度、电量、WiFi 最近 RSSI、相册当前序号/状态；右侧 328×246 相册区）可在设备设置页第7项“相册 UI”切换并持久化；两种模式共享 `/sdcard/ai-dash/frames`、轮播间隔、手动翻页、暂停/继续和返回 Dashboard 的按键逻辑。
- **上位机图片编辑**：自动识别格式、尺寸、EXIF 方向和透明通道；支持 ±180° 旋转（1° 步进）、翻转、平移/缩放裁剪、自动色阶、亮度/对比度/阈值、四种黑白抖动算法和实时 1-bit 预览。输出标准 BMP 后分块上传到设备。
- **SD 卡文件管理**：上位机可浏览、新建目录、上传、下载、重命名、递归删除 `/sdcard` 下任意目录和文件，并显示容量/剩余空间。
- **WiFi 扫描与快速配网**：由设备扫描附近 2.4GHz 网络，上位机选择 SSID/输入隐藏 SSID、输入密码、保存并连接，并反馈连接成功或失败。
- **温湿度历史**：每 30 秒采样写入 TF 日志；环境历史页显示大号时钟、温湿度曲线、1/6/12 小时窗口和分页采样日志。
- **TF 事件日志**：JSONL 记录启动、网络、余额、设置和传感器事件；两段 5 MiB 上限滚动。日志不写 API Key、WiFi 密码或认证头。
- **基础 HTTPS OTA**：串口 `ota <manifest URL>`，支持版本/长度/SHA-256 校验、活动槽切换和失败自动回滚。

## 硬件与软件要求

| 项目 | 要求 / 已验证环境 |
|---|---|
| 开发板 | Waveshare ESP32-S3-RLCD-4.2（ESP32-S3-WROOM-1-N16R8，16 MB Flash、8 MB PSRAM） |
| 屏幕 | ST7305，400×300，1-bit 反射式单色屏 |
| 板载外设 | PCF85063 RTC、SHTC3 温湿度、电池 ADC、TF 卡槽 |
| TF 卡 | FAT32，建议 ≥128 MB；相框单张 BMP 约 15 KB，日志硬上限 10 MiB |
| 固件 | 本仓库 `AIQuotaMeter.ino`；已验证 Arduino-ESP32 **3.3.12-cn**、LVGL **9.3.0**、SensorLib **0.3.1**；告警音内嵌 Apache-2.0 的 ES8311 驱动子集 |
| 电脑端 | Windows 10/11；.NET Framework 4.8；单文件 `AIQuotaKeyManager.exe`，无需安装、无需联网* |
| USB | 支持数据传输的 USB 线；默认串口 115200 8N1 |

注：上位机自身不访问互联网；设备联网是 ESP32 的 WiFi 连接。

## 快速开始

### 1. 烧录固件

推荐的首次烧录方式是使用 Arduino IDE 打开 `AIQuotaMeter.ino`，板型选择 **ESP32S3 Dev Module**，并设置：

- USB Mode: **Hardware CDC and JTAG**
- USB CDC On Boot: **Enabled**
- Flash Size: **16MB**、PSRAM: **OPI PSRAM**
- Partition Scheme: **3MB App / 9.1MB FATFS**（`app3M_fat9M_16MB`）
- CPU Frequency: 240MHz、Upload Speed: 921600

也可以使用 Arduino CLI：

```powershell
$cli = 'E:\Software\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe'
$fqbn = 'esp32:esp32:esp32s3:UploadSpeed=921600,USBMode=hwcdc,CDCOnBoot=cdc,MSCOnBoot=default,DFUOnBoot=default,UploadMode=default,CPUFreq=240,FlashMode=qio,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,DebugLevel=none,PSRAM=opi,LoopCore=1,EventsCore=1,EraseFlash=none,JTAGAdapter=default,ZigbeeMode=default'
$build = Join-Path $env:TEMP 'aiquota_meter_build'
& $cli compile --fqbn $fqbn --build-path $build .
& $cli upload -p COM3 --fqbn $fqbn --input-dir $build   # COM3 仅为示例，请换成实际端口
```

两种现成烧录包与官方 ESP Flash Download Tool 步骤见 **[releases/v0.11.0/FLASHING.md](releases/v0.11.0/FLASHING.md)**：

- **已有兼容 AIQuotaMeter 固件的同款板**：烧录 [AIQuotaMeter-v0.10.0-esp32s3.bin](releases/v0.11.0/AIQuotaMeter-v0.11.0-esp32s3.bin)（app-only 应用镜像，app0 偏移 `0x10000`，保留 NVS 配置）。
- **全新空白板/分区不确定**：烧录 [AIQuotaMeter-v0.10.0-esp32s3-factory.bin](releases/v0.11.0/AIQuotaMeter-v0.11.0-esp32s3-factory.bin)（2 MB 整机：bootloader/分区表/otadata/app0，写入 `0x0000`；会清空内部 NVS，外置 TF 图片不受影响）。

也可以继续用上面的 Arduino 方式从源码编译上传。

### 2. 启动电脑上位机

直接运行 [releases/v0.11.0/AIQuotaKeyManager-v0.11.0.exe](releases/v0.11.0/AIQuotaKeyManager-v0.11.0.exe)（与 v0.9.1 同一上位机构建，程序无改动）：

1. 用 USB 线连接开发板，关闭其他串口监视器/工具，避免占用端口。
2. 在顶部“串口”下拉框选择开发板端口（如 COM3），点击 **连接**；识别到固件后显示 `已连接 · v0.11.0`。
3. 设备刚启动或烧录后可稍等几秒再连接。
4. 顶部四个入口：**WiFi 配网**、**余额守护**、**相框 / 文件**，以及下方主窗口中的账号管理。

> EXE 未签名，Windows SmartScreen 可能提示；请确认文件来自本仓库 Release。[SHA256SUMS.txt](releases/v0.11.0/SHA256SUMS.txt) 提供校验值。

### 3. 首次配置建议顺序

1. **WiFi 配网**：连接 2.4GHz WiFi；成功后可看到余额 Fresh。
2. **账号管理**：新增 API Key Profile，绑定到左/右余额卡。
3. 可选：打开 **余额守护**，按需启用本地提示音与账号阈值；默认保持关闭。
4. 可选：上传单色相框图片；在设置页第 6 项进入相框，第 7 项“相册 UI”切换全屏相册 / 信息栏相册（默认全屏相册）。

## 设备操作指南

板上有两个物理键：**KEY** 和 **BOOT**。短按用于切换/调整，长按约 1.2 秒用于返回、刷新全部或暂停。

| 当前页面 | KEY 短按 | KEY 长按 | BOOT 短按 | BOOT 长按 |
|---|---|---|---|---|
| **Dashboard** | 在 左余额卡 → 右余额卡 → 温湿度 三个焦点间切换 | 进入设置页 | 打开焦点项：余额详情，或温湿度历史大屏 | 刷新全部余额 |
| **余额详情** | 返回 Dashboard | — | 仅刷新当前槽位账号 | 刷新两个槽位 |
| **环境历史** | 返回 Dashboard | 返回 Dashboard | 切换 1h / 6h / 12h 窗口 | 下一组 3 条采样日志 |
| **设置页** | 选择下一项 | 返回 Dashboard | 调整/确认当前项 | 时区项：-30 分钟 |
| **相册（全屏或信息栏）** | 上一张 | 返回 Dashboard | 下一张 | 暂停 / 继续（暂停角标） |

### 设置页项目

1. 界面动画（开/关）
2. 语言（简体中文 / English）
3. 固定时区偏移（短按 +30 分钟，长按 -30 分钟；默认 UTC+08:00）
4. 余额轮询间隔（5 / 10 / 15 / 30 / 60 分钟）
5. 清除凭据（二次确认；清除 WiFi、全部 API Profile/Key/余额缓存和槽位绑定，保留偏好与轮播间隔）
6. **单色相框**（BOOT 短按进入相册；全屏或信息栏布局由第7项决定）
7. **相册 UI**（BOOT 短按在“全屏相册”/“信息栏相册”间切换，立即保存到 NVS；默认全屏相册；选择第6项后按 BOOT 进入相册）

> 前6项的名称、顺序与行为保持不变；相册 UI 的切换只改变显示布局，不改相册目录、轮播间隔、当前图片、暂停状态，也不要求重传图片。

### Dashboard 与状态说明

- 两张卡都绑定账号后，Dashboard 显示余额主卡；无账号显示“未分配账号”。
- **正常 / Fresh**：最近一次联网查询成功。
- **缓存 / CACHE / Stale**：显示 TF/NVS 中最近成功值；设备未刷新的值不会伪装成 Fresh。
- **鉴权失败 / AUTH ERROR**：Key 无效或过期，自动轮询暂停；在上位机换 Key 或手动刷新恢复。
- **网络错误 / 协议错误**：保留最近成功余额，同时按退避重试。
- **余额守护（v0.9.0）**：启用规则的账号发生低余额/预计可用不足/鉴权失败/账号不可用/数据过期时，卡片标题前显示 `!`、底部显示主摘要，详情页显示原因和趋势估算。任意实体键按下会确认当前全部告警并停止后续重复音，同时保留原导航动作；也可从上位机“余额守护”→“全部确认”确认。确认只静音重复，条件恢复前屏幕提示保留。规则/设置都在上位机完成，设备设置页原6项保留，**v0.10.0** 新增第7项“相册 UI”。**v0.9.1**：缩小告警 I2S DMA/任务栈，释放约21 KB 内部堆，修复再次联网 TLS 内存不足；修复上位机左右卡“立即刷新”按钮的循环闭包越界。
- 默认 xixiapi 主卡四舍五入到分，DeepSeek 保留两位；完整原始金额仍在缓存、详情页、上位机列表和 TF 日志中。

## 上位机操作指南

### 1. WiFi 配网

1. 顶部点击 **WiFi 配网**，窗口会自动让设备扫描附近 2.4GHz 网络。可随时点 **扫描附近网络**。
2. 列表显示 SSID、信号 dBm、信道、是否加密；同一 SSID 的多个接入点只保留最强信号，按信号排序。
3. 选中网络会填入 SSID；隐藏网络可手动输入 SSID。
4. 输入 WiFi 密码（默认隐藏，可点“显示密码”或“粘贴”）。密码框可留空表示开放网络。
5. 点击 **保存并连接**。若已有配置，会确认是否覆盖当前 WiFi；写入后窗口持续显示设备连接结果，最终提示成功或失败。
6. 成功后可继续使用设备原有余额刷新流程；设备按需开启射频以降低功耗。

**注意**：
- 设备只支持 2.4GHz；仅 5GHz 的路由器/热点无法连接。
- 新配置会覆盖旧配置；如果失败（SSID 不可达或密码错误），请重新选择正确网络/密码再试。
- 上位机不保存 WiFi 密码或 SSID 到文件；密码只在 USB 配置时发送。但设备按既定可信共用模型在 NVS 中明文保存 WiFi 和 API Key。

### 2. 账号与卡片绑定（主窗口）

- **新增账号**：右侧选择类型（DeepSeek 官方 / xixiapi）、别名、粘贴 API Key，点击“保存新账号”。Key 输入框默认隐藏，可“粘贴”。
- **绑定卡片**：底部“左余额卡 / 右余额卡”下拉框选择账号即自动绑定并刷新；选“未绑定账号”解除。两卡可绑定任意账号，甚至同类型/同一账号。
- **修改别名**：选中账号，修改别名后“保存修改”；不需要重新输入 Key。
- **更换 Key**：选中账号，粘贴新 Key 后“保存修改”；会清除该账号旧缓存并等待下次刷新。留空则保留原 Key。
- **删除**：确认后删除该 Profile、Key、缓存并解除绑定；其他账号不受影响。
- **立即刷新**：右侧按钮刷新当前账号绑定的卡片；“扫描/刷新”等操作需保持串口连接。
- 中文别名最多约 7 个汉字（23 UTF-8 字节），仅允许界面内嵌字形集中的中文（350 字，含“备用、账号、测试、公司、家庭、小王”等）或 ASCII 字符。留空自动生成 `DeepSeek N` / `xixiapi N`。

### 3. 余额守护（v0.9.0）

1. 顶部点击 **余额守护**。窗口顶部是全局提醒设置，下面是全部账号规则/实时状态列表，选中账号后在下方编辑规则。
2. **提醒设置**：
   - 自动发声：默认关闭；关闭时屏幕告警仍工作。试听按钮忽略此项和静音时段，但使用设备已保存音量（0 则无声）。
   - 音量 0–100%（默认50%）；重复提醒 不重复/30分钟/1小时/3小时（默认1小时，只对尚未确认且仍持续的告警生效）。
   - 静音时段：默认开启22:00–08:00，输入 `HH:MM`，支持跨午夜；起止相同=不静音。静音期间不播声音，屏幕告警保留；若告警在静音期间从未发声，会在静音结束后按计划补发一次。
3. **账号规则**：勾选“启用此账号的告警”后，才监控该账号的鉴权失败/账号不可用/数据过期；未绑定卡片的账号可预配置但不实际监控。
   - **低余额阈值**：勾选并输入正数金额，最多6位小数；币种固定为设备最近成功数值余额的币种。若尚无可用数值余额/币种或币种不一致，设备会拒绝并提示先刷新。触发严格小于阈值，回升至阈值105%才清除，避免阈值附近抖动。
   - **预计可用不足**：勾选后填1–99天（默认3天）；需要趋势有效、日耗>0且预计可用天数低于设定值。回升至阈值120%或趋势无效/无消耗时清除。
4. 点击 **保存账号规则**：设备保存 NVS，并请求刷新该账号对应绑定槽，随后重新评估；列表/编辑区会显示告警或已确认状态。点击 **全部确认** 等同于任意键确认；**刷新状态** 可手动更新列表。
5. **五类告警**：低余额（余额低于阈值）、预计可用不足（趋势预测）、鉴权失败（401/403）、账号不可用（响应可用标记为否）、数据过期（超过 `max(3×轮询间隔,15分钟)` 未成功更新）。鉴权失败期间不会重复报数据过期；同一 Profile 绑两卡也只算一个告警、只发一次提示音。
6. **趋势估算**：设备从 TF 日志最近24小时的 Fresh 数值样本计算，只在具备至少3个样本、有效覆盖≥6小时且覆盖≥观察跨度50%时显示。相邻样本间隔超过 `max(2×轮询,30分钟)` 的断档不计入覆盖；只累计余额下降，余额上升视为充值/返还、不计为消耗。界面显示 `估算日耗` 与 `可用约 N 天`；数据不足/时钟无效时显示“趋势数据不足”。这是估算而非账单，采样间隙内的充值再消耗或长期断网可能导致低估。
7. **设备按键与告警恢复**：任意键确认不改变当前页面/按键原功能；确认状态写入 NVS，普通重启不重复。充值到阈值以上/新 Fresh 恢复后，对应告警自动清除；换 Key、删除账号、清凭据会清除对应告警状态（清凭据删除全部账号规则，保留全局声音/静音设置）。

### 4. 单色相框与文件管理

顶部点击 **相框 / 文件** 打开图片与 TF 管理窗口：

**左侧 图片编辑**
1. **选择图片…**：支持 JPEG / PNG / BMP / GIF / TIFF；显示格式、原始尺寸、EXIF 方向、透明通道（透明层在白底合成）。
2. 默认按原方向 4:3 居中裁剪覆盖到 400×300；竖图默认保持竖直，不会自动旋转。
3. **旋转°**：-180..180，步进 1°；也可用 −90°/+90° 按钮。可选“竖图自动90°”，在下次载入图片时生效。支持水平/垂直翻转。
4. **预览区**：拖动平移裁剪，滚轮缩放；“裁剪缩放%”可输入 100–1200，数值越大取景越紧；“重置裁剪”恢复居中。
5. 亮度/对比度/阈值（步进 5/5/1）、自动色阶、反相；单色算法可选 Floyd–Steinberg、Atkinson、有序 4×4、阈值文字。
6. **文件名**和**设备目录**默认 `/sdcard/ai-dash/frames/<源文件名>.bmp`，点击 **上传到设备相框**。成功后会再次读取设备列表并显示进度/校验结果。

**右侧 SD 文件管理**
- 路径栏可输入 `/sdcard/...` 任意目录，点“转到”；“上一级”“刷新”。列表显示名称、类型、大小、修改时间；显示总容量/剩余空间。
- **新建文件夹**、**上传文件…**（任意本地文件）、**下载**、**重命名**、**删除**（文件夹递归删除）。
- 根目录 `/sdcard` 不可删除/重命名；`/sdcard/ai-dash/frames/` 中只有合法 400×300 1-bit BMP 会参与相册播放。
- 旧版历史日志位于 `/sdcard/ai-dash/history*.log`；`log clear` 只清除历史日志，不会删相框目录。通过文件管理器删除日志是永久操作，需二次确认。

### 5. 相册格式与轮播

- 相框目录：`/sdcard/ai-dash/frames/`。
- 支持的文件：**400×300、1-bit 标准 BMP，固定 15,662 字节**（62 字节头/调色板 + 300×52 字节像素行；index0 黑、index1 白）。上位机会自动生成该格式，不建议手动改写。
- 轮播按文件名字典序循环；`photo.config` / 上位机“轮播”下拉可选：关闭（仅手动）、30 秒、1 分钟、5 分钟、15 分钟、1 小时；默认 60 秒。
- 空相册、无 TF 卡、无效 BMP 会显示对应提示页；不崩溃。信息栏模式下该提示只显示在右侧相册区，顶栏和左栏其余状态保持显示。

### 5.1 相册双 UI（v0.10.0 新增；v0.11.0 信息栏重设计）

- **入口与持久化**：设置页第7项“相册 UI”。`KEY` 选择该项目，`BOOT` 在全屏相册/信息栏相册间切换，立即写入内部 NVS 键 `aiqm/photo_ui`（`0`=全屏，默认；`1`=信息栏）。升级后未设置时保持原全屏相册。
- **全屏相册（原模式）**：固定显示 400×300 原图；继续使用直接面板 raw 刷新，不经过 LVGL 合成；暂停角标与 v0.9.1 同像素位置。三张测试图与源 BMP 逐像素一致，暂停角标逐像素一致，空相册错误页与 v0.9.1 截图字节完全一致。
- **信息栏相册（v0.11.0 布局）**：
  - **顶栏**：高 44px。左侧大号时钟 `HH:MM:SS` 使用专用 `uiFont36`（实际墨高 25px），在左区居中；右侧两行保持原字号：日期+星期（14px）与真实农历（12px），整体右对齐到最右边距。
  - **左栏**：`64×248` 外框（原 60×248），去掉竖排标题与文字说明。五组“22×18 1-bit 图标 + 居中数值”纵向排列，以短线分隔：温度计 + `27.3℃`；水滴 + `27%`；按百分比填充的电池图标 + `91%`；WiFi 弧线 + 最近一次连接 RSSI（如 `-62dBm`，无有效值/未配置时加斜线并显示 `--`）；相片图标 + `当前序号/总数`（如 `1/3`）。
  - **相册状态图标**：有图时显示相片图标与 `当前/总数`，暂停时图标叠加暂停双竖线并保留计数；空相册为空相片框 + `0`；无效 BMP 为斜线相片框 + `!`；无 TF 卡为斜线 SD 图标 + `--`；载入中三点图标 + `--`；其他错误斜线相片框 + `!`。
  - **右侧**：`328×246`（精确 4:3）相册画布与边框坐标保持不变，仍将整张 400×300 按 **0.82×** 中心采样最近邻完整显示，不裁剪、不拉伸。画布缓存约 10 KB 放 PSRAM；顶部/左栏与相册区互不重叠。
- **电量与网络说明**：电量百分比来自既有电压曲线估算；WiFi 数值来自网络任务已有的 `WiFi.RSSI()`，经 `WifiState` 事件带入界面模型。固件按需关闭射频，因此显示的是**最近一次成功连接的 RSSI**，待机时保留，重启后首次联网前显示 `--`；它不代表实时在线状态。
- **相册计数**：`PhotoService` 在每次成功载入/翻页/自动轮播/重载时按字典序遍历相册 `.bmp` 文件名统计总数和当前序号（不逐张读取校验）；无效文件/目录混用时进入 `!` 状态。
- **农历**：采用香港天文台（HKO）官方公历与农历对照表生成紧凑年表 199 年（农历 1901–2099；支持公历 1901-02-19 至 2100-02-08），支持闰月与春节跨年。中文显示如 `农历冬月十九`、`农历腊月廿九`、`农历正月初一`、`农历闰五月初一`；英文为 `Lunar 11/19`、`Lunar leap 11/1` 等本地化形式。超出范围或时钟无效显示 `农历 --` / `Lunar --`，不伪造。
- **共享行为与错误态**：信息栏与全屏共用 `PhotoService` 的同一目录、同一轮播计时/暂停/上一张/下一张逻辑；暂停徽标位于右侧相册区右上角。空相册、无 TF、无效 BMP 等状态只占右侧相册区，顶栏和左栏继续更新；切换回全屏仍显示原错误页。
- **上位机兼容**：v0.9.1 上位机无需重编即可继续管理图片和设置轮播间隔；设备 `photo.status` 额外返回 `uiMode`，`photo.config` 接受可选的 `uiMode`（只改布局）或 `interval`（原接口）。实机已验证旧式只带 `interval` 的调用、只改 `uiMode`、同时修改以及非法值拒绝；v0.11.0 未改协议。

### 6. 串口等高级接口

日常配置请用上位机。上位机实际通过 USB CDC 串口发送 `@@AQM` JSON 行协议；供调试/二次开发的协议与命令：

| 协议/命令 | 用途 |
|---|---|
| `hello`, `list`, `add`, `update`, `delete`, `bind`, `refresh` | 账号 Profile 管理（响应不回传 Key） |
| `wifi.status`, `wifi.scan`, `wifi.set {ssid,password}` | WiFi 状态、设备扫描、保存配置；密码不回传 |
| `guard.status`, `guard.set`, `guard.rule`, `guard.ack`, `guard.test` | 余额守护状态/全局提醒/账号规则/确认/试听（见报告与上位机 README） |
| `photo.status`, `photo.config {interval?, uiMode?}` | 相框状态（含 `uiMode`: 0=全屏, 1=信息栏）与轮播间隔/相册 UI 配置；保留只带 `interval` 的旧调用，非法 `uiMode` 返回 `bad_ui_mode` |
| `fs.list`, `fs.free`, `fs.mkdir`, `fs.rename`, `fs.remove` | SD 卡目录/文件管理 |
| `fs.put.begin/chunk/end/abort`, `fs.get.begin/chunk/end` | 分块上传/下载（384 B 原始块、CRC32、临时文件原子提交） |
| 文本串口 `help`, `status`, `wifi`, `key`, `clear`, `poll`, `photo`, `log`, `ota`, `snapshot`, `simkey`, `audio`, `guard` | 诊断/底层维护/OTA/测试命令；`guard selftest` 运行内置逻辑测试，`guard qa trend <id>` 仅向RAM注入6h合成趋势供验收 |

协议格式、校验字段和错误码见 [docs/v0.9.0-balance-guard.md](docs/v0.9.0-balance-guard.md)、[docs/v0.8.1-wifi-provisioning.md](docs/v0.8.1-wifi-provisioning.md)、[docs/v0.8.0-photo-frame-file-manager.md](docs/v0.8.0-photo-frame-file-manager.md) 和 [docs/v0.7.0-key-profile-manager.md](docs/v0.7.0-key-profile-manager.md)。

## 存储与数据

| 数据 | 位置 | 说明 |
|---|---|---|
| WiFi 凭据、API Profile/Key、偏好、槽位绑定、余额缓存 | 内部 NVS 命名空间 `aiqm` | 重启保留；含 `photo_ui` 相册 UI 偏好；清凭据不会清偏好、相册 UI 和轮播间隔 |
| 余额守护全局设置、每账号规则、告警 latch/确认/最近发声 | 内部 NVS `guardset` / `gpNN` | 重启保留确认状态与规则；清凭据删规则、保留全局提醒设置；换Key清该账号告警/趋势session |
| 相框 BMP | `/sdcard/ai-dash/frames/*.bmp` | 400×300 1-bit，单张 15,662 B |
| 事件日志 | `/sdcard/ai-dash/history.log`, `history.1.log` | JSONL；每段 5 MiB，总计硬上限 10 MiB；滚动删除旧段 |
| 温湿度采样日志 | 同上，`ev:"env"` | 成功约每 30 秒一条，含 epoch/temp_c/rh/ok；失败写 ok:0 |
| 余额守护趋势与告警事件 | 样本从 `balance` Fresh 日志重载；告警写 `ev:"alert"` | 趋势只保留绑定账号最近24h数值样本于PSRAM≤512/账号；告警记录 trigger/ack/clear/sound/reminder，无API Key/密码 |
| 环境历史缓存 | PSRAM 环形缓存 | 最多 1440 点（约 12 小时），从 TF 日志重载 |

- 日志记录事件和结果，不写 API Key、WiFi 密码、Authorization 头、IP/MAC。
- 设备目前是**可信共用**模型：NVS 中的 WiFi/API Key 为明文，未启用 Flash Encryption、安全启动或设备 PIN。请勿把设备/Flash 镜像交给不可信的人。
- 上位机保存上次使用的串口号到 `%APPDATA%\AiQuotaMeterKeyManager\settings.txt`，不含密钥或 WiFi 配置。API Key/ WiFi 密码只存在于配置过程中的内存/剪贴板；保存后相应输入框清空。Windows 剪贴板是系统级共享的，使用后请自行清理。

## 从源码构建

### 固件

依赖：Arduino IDE 2.3.11 或 Arduino CLI，ESP32 Arduino 核心 3.3.12-cn，LVGL 9.3.0，SensorLib 0.3.1（以及其他 ESP32 核心自带库）。ES8311 告警音频驱动已作为 Apache-2.0 源码子集放在 `src/esp_codec_dev/`，无需额外安装库；`rollback_hook.cpp` 提供 OTA 延迟自检 C 链接回调。打开 `AIQuotaMeter.ino` 后按上面的板型设置编译/上传。纯 ASCII 的临时 `--build-path` 可避免部分中文路径下链接器问题。

### Windows 上位机

源码位于 `tools/key_manager/`：

- `Program.cs`：主窗口、串口客户端、账号管理
- `PhotoManager.cs`：图片识别/裁剪旋转/抖动预览/上传与 SD 文件管理
- `WifiManagerForm.cs`：WiFi 扫描与配网
- `GuardManagerForm.cs`：余额守护设置、账号规则、状态与试听
- `build.ps1`、`app.ico`

在 PowerShell（Windows）中运行：

```powershell
cd tools\key_manager
.\build.ps1
```

脚本调用 .NET Framework 4.8 自带的 C# 5 编译器 `csc.exe`，生成单文件 `AIQuotaKeyManager.exe`，不需要 Visual Studio 或第三方包。

## 仓库结构

```text
AIQuotaMeter.ino       设备入口、主循环、采样/按键/OTA 接入
app_state.h            设备状态模型
config.h / config_store.*  板级常量、NVS 偏好/Profile/缓存
network_service.*      独立网络任务：WiFi、SNTP、余额查询、扫描、OTA 调度
photo_service.*        相框 BMP 校验/轮播 + SD 文件协议/分块传输
serial_console.*       USB CDC 串口台与 @@AQM 协议
ui.* / ui_font_*.c      LVGL 1-bit 界面、七段数字、双相册 UI、字体（含 36px 大时钟 uiFont36）
lunar.*                 HKO 官方农历年表 1901–2099 与公历→农历/中英文格式化
display_st7305.*       ST7305 显示驱动与帧发送
board.*                RTC、SHTC3、电池 ADC
balance_guard.*        余额守护纯逻辑：趋势估算/告警状态机/确认重复调度
guard_selftest.cpp     余额守护内置确定性测试
money_utils.*          金额 micros 解析/格式化/币种归一
alert_audio.*          ES8311 仅输出短提示音/PA 控制
src/esp_codec_dev/     内嵌 Espressif Apache-2.0 ES8311 输出驱动子集
history_log.*          TF JSONL 日志/环境历史/趋势样本恢复/滚动
rollback_hook.cpp      OTA 延迟验证 C 链接回调
ota_update.*           HTTPS OTA 与回滚
trust_roots.h          DeepSeek / xixiapi HTTPS 信任锚
tools/key_manager/     Windows 单文件上位机源码
tests/                 解析器漏测试夹具
docs/                  版本报告、实机截图、协议和回归记录
releases/              各版本固件、上位机与校验和
THIRD_PARTY/           第三方许可与归属
```

## 文档

- [v0.11.0 信息栏相册重设计：大时钟、右对齐日期/农历、图标化数值左栏 / 实机验收](docs/v0.11.0-info-bar-redesign.md)
- [v0.10.0 双相册 UI：信息栏相册、农历与设置切换 / 实机验收](docs/v0.10.0-dual-photo-ui.md)
- [v0.9.1 刷新 TLS 内存不足与上位机立即刷新越界修复](docs/v0.9.1-refresh-memory-fixes.md)
- [v0.9.0 余额守护实现与实机验收](docs/v0.9.0-balance-guard.md)
- [v0.9.0 余额守护方案](docs/v0.9.0-balance-guard-plan.md)
- [v0.8.1 WiFi 扫描与快速配网](docs/v0.8.1-wifi-provisioning.md)
- [v0.8.0 单色相框 / 图片编辑 / SD 文件管理](docs/v0.8.0-photo-frame-file-manager.md)
- [v0.7.0 多账号 Profile 与密钥管理](docs/v0.7.0-key-profile-manager.md)
- [v0.6.0 界面/温湿度历史报告](docs/v0.6.0-ui-env-history.md)
- [v0.5.0 OTA / 回滚验证](docs/v0.5.0-ota-rollback.md)
- [完整开发与验证记录（含 v0.1–v0.8.1 历史）](CHANGELOG.md)
- [上位机源码说明](tools/key_manager/README.md)
- [第三方声明与许可](THIRD_PARTY_NOTICES.md)

## 当前发布（v0.11.0，2026-12-27）

- 构建统计：`Sketch uses 1,802,079 bytes (57%)`；`Global variables use 144,544 bytes (44%)`，剩余 183,136 B（v0.10.0 为 144,400 B）。新增 36px 时钟字库约 16.8 KB Flash；左栏 5 个 22×18 图标 canvas 的 PSRAM 缓冲约 320 B，右侧相册画布约 10.1 KB PSRAM 不变。
- [AIQuotaMeter-v0.11.0-esp32s3.bin](releases/v0.11.0/AIQuotaMeter-v0.11.0-esp32s3.bin) — **1,802,224 B**，SHA-256 `f35011cc6a7db0ceb7b739a051fb7f63f27ae61b19c66d20b6925c1574bbc0e7`（app-only 应用槽镜像；已有兼容固件写入 `0x10000`，保留 NVS）
- [AIQuotaMeter-v0.11.0-esp32s3-factory.bin](releases/v0.11.0/AIQuotaMeter-v0.11.0-esp32s3-factory.bin) — **2,097,152 B**，SHA-256 `bee240a1302fde1a52b8a64779e3ca43e8bc12cb5a074987c7e7695a9f69dbec`（factory 整机镜像；空白/分区不确定板写入 `0x0000`，清内部 NVS）
- [AIQuotaKeyManager-v0.11.0.exe](releases/v0.11.0/AIQuotaKeyManager-v0.11.0.exe) — **192,000 B**，SHA-256 `ab30327b04d230d10e71639036b40ef601a948a43edeeb8dda7f12f47fc6483d`（未签名；上位机未改动，与 v0.9.1/v0.10.0 字节一致）
- [AIQuotaKeyManager-v0.11.0-source.zip](releases/v0.11.0/AIQuotaKeyManager-v0.11.0-source.zip) — **77,018 B**，SHA-256 `cfaeba69b117bad857cf4713ee0f67493397c0153308bfc9c852fcdeb8de593e`（同一未改动源码包）
- [FLASHING.md：Flash Download Tool / esptool 两种场景烧录步骤](releases/v0.11.0/FLASHING.md) · [releases 索引](releases/README.md) · [SHA256SUMS.txt](releases/v0.11.0/SHA256SUMS.txt)
- [v0.11.0 信息栏重设计报告与实机验收](docs/v0.11.0-info-bar-redesign.md)
- 本版内容：仅重设计信息栏相册——顶栏大时钟（36px 字库）居左居中、日期/星期/农历保持原字号右对齐到最右侧；左栏取消竖排文字，改为五组自绘 1-bit 图标+数值：温度、湿度、按比例填充的电池百分比、最近一次 WiFi 连接 RSSI（dBm）、相册当前序号/总数及暂停/空/无效/无卡状态图标。右侧 328×246 相册画布与 0.82× 最近邻缩放逐像素不变；全屏相册、设置第7项/NVS/协议、农历和 WiFi/账号/守护/文件/OTA 功能无行为变化。
- 实机验证：大时钟与右侧日期/农历中英文无重叠；相册按 1/3→2/3→3/3 更新，自动轮播与暂停图标正确；右侧画布双图逐像素差异 0；切回原全屏图与源 BMP 逐字节一致；空相册 `0` 与无效 BMP `!` 图标正确；设置第7项切换与硬复位保持 `uiMode=1, interval=60` 通过。
- 实机最终状态：设备运行 v0.11.0；`photo_ui=1`（信息栏相册），轮播 60 秒，简体中文，时区 UTC+08:00，轮询 5 分钟；测试 BMP 与无效文件已删除，相册恢复为空，页面停在 Dashboard。
- 历史版本（v0.10.0/v0.9.1/v0.9.0 及更早）发行物和报告保留不变；[v0.10.0 双相册报告](docs/v0.10.0-dual-photo-ui.md) 与 [v0.9.1 修复报告](docs/v0.9.1-refresh-memory-fixes.md) 可继续查阅。

## 已知限制

- 设备只支持 DeepSeek 官方 `/user/balance` 与 xixiapi `/v1/usage` 两种服务，不支持自定义 API 地址/其他中转站。
- WiFi 仅 2.4GHz；开放网络/加密网络的连接仍取决于路由器配置和信号。
- 上位机仅支持 GDI+ 可解码的常见图片（JPEG/PNG/BMP/GIF/TIFF，GIF 取第一帧）；**不支持 HEIC/WebP**。
- 图片/文件传输单次上限 128 MiB，只支持一个上传/下载会话；上传过程中断线会留下由设备在超时后清理的隐藏临时文件。
- 相框仅在顶层页面显示 BMP；不播放 GIF/视频/灰度图。固件仍只接受 400×300 1-bit BMP；信息栏模式把该 400×300 整图等比显示到 328×246，这不是接受其他尺寸的输入。
- 信息栏相册显示的网络数值是最近一次成功连接的 WiFi RSSI（固件在轮询窗口间关闭射频，待机时保留最近值，重启后未联网时为 `--`），不是实时在线状态指示；相册序号按排序后的 `.bmp` 文件名统计，不逐张校验内容，目录混入无效文件时以 `!` 状态提示。
- 信息栏相册的农历表覆盖公历 1901-02-19 至 2100-02-08；范围外或 RTC 无效显示 `农历 --` / `Lunar --`。本次实机设置 2100-01-01 被设备 RTC 判为无效日期（显示回退文案），故农历表的最末端日期仅在主机侧逐日核对，未在实机时钟走到。无 TF 卡的物理拔卡测试本次未执行；空相册与无效 BMP 在信息栏模式已实机验证，无 TF 沿用同一状态渲染路径。
- 尚未实现深度省电、tickless light sleep、云端同步或 OTA 签名验签/托管一键升级；OTA 通过 USB 串口命令触发。
- 余额守护提示音只做本地扬声器短音，不支持语音/远程推送；默认关闭自动发声。趋势是按采样余额下降推算的估算值，非账单，不承诺剩余天数精度；真实累计6小时趋势在本次验收中由合成样本验证。
- 告警重复间隔及跨午夜静音的长时间等待未逐一实机等待，由设备内置自测验证；鉴权失败/账号不可用/数据过期故障注入由自测覆盖，真实链路覆盖了低余额、可用不足（QA趋势）、静音、确认与持久化。
- 上位机 EXE 未签名；单个设备只应由一个程序占用串口。
- 开放网络、WPA3-only、5GHz-only、多次分配器/其它 TF 卡未做独立实机矩阵验证；当前实机环境为 16 MB Flash、8 MB PSRAM、128 MB 级 FAT32 TF 卡。

## 常见问题

- **连接失败/端口被拒绝**：关闭 Arduino 串口监视器和其他终端，确认 USB 线可传数据，点“刷新”后重新选择端口并连接。
- **余额显示缓存**：设备按选定的轮询间隔才联网；在上位机点击“立即刷新”或页面长按 BOOT 刷新全部。登录/Key 错误会显示鉴权失败。
- **图片不显示**：确认图片在 `/sdcard/ai-dash/frames/` 且由上位机上传（标准 400×300 1-bit BMP，15,662 B）；旧格式或损坏 BMP 会被跳过。
- **中文别名显示为问号/被拒**：设备字体为内嵌子集，上位机会拒绝字库外字符；请改用英文、数字或提示中支持的常用汉字。
- **WiFi 配网后无法联网**：设备只能连接 2.4GHz；新配置会覆盖旧配置，确认 SSID/密码正确并重新扫描选择后重试。
- **余额守护没有响**：确认该账号已绑定且规则启用；检查自动发声已开、音量>0、当前不在静音时段、没有已确认。静音时段只影响声音，屏幕告警仍显示；RTC无效时静音判断失效但STALE不判断。
- **趋势显示数据不足**：至少需要3个数值Fresh样本、6小时有效覆盖且覆盖≥跨度50%；断网/断档、UNLIMITED、账号不可用、币种变化会清空或暂停趋势。重启会从TF日志尾恢复最近24h样本。
- **镜像能直接刷吗**：Release 中 `.bin` 是应用镜像，适用于已有兼容 bootloader 和分区的板卡；新板请用 Arduino 方式编译并上传，或使用完整烧录工具链。

## 归属

ST7305 初始化/像素布局参考并修改自 QuotaFrame 及 Waveshare 工厂驱动；告警音频使用 Espressif Apache-2.0 ES8311 驱动子集并修改（见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)）。LVGL、Arduino-ESP32、SensorLib 为外部依赖，其许可和归属见同文件。

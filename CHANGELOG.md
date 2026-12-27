# AIQuotaMeter · ESP32-S3-RLCD-4.2

## v0.11.0（2026-12-27）信息栏相册重设计：大时钟、右对齐日期/农历、图标化数值左栏

- 顶栏：新增 `uiFont36`（实际墨高 25px）大号时钟 `HH:MM:SS` 在左区居中；日期+星期与真实农历保持原字号、两行右对齐到最右侧；顶栏仍 44px，不挤压右侧 328×246 相册区。
- 左栏：取消竖排“温湿度数据”和中英文标题，改为 64×248 窄栏内五组自绘 1-bit 图标+数值：温度计 `27.3℃`、水滴 `27%`、按比例填充的电池 `91%`、WiFi 弧线+最近一次连接 RSSI `-67dBm`、相片图标+相册 `当前序号/总数`（暂停时叠暂停符号）。空相册为空相片框+`0`，无效 BMP 为斜线相片框+`!`，无卡/载入中为相应图标+`--`。
- 数据：`WifiState` 事件与 `AppModel` 增加最近连接 RSSI（只从既有 `WiFi.RSSI()` 结果传递，不增加联网）；`PhotoService` 在成功载入时按排序 `.bmp` 文件名统计当前序号/总数并传入 UI。
- 回归：右侧画布与 0.82× 最近邻逐像素差异 0；`photo.config` 实时切回全屏与源 BMP 逐字节一致；1/3→2/3→3/3、暂停图标、自动轮播、空/无效状态、中英文、设置页第 7 项切换与硬复位后 `photo_ui=1, interval=60` 保持均实机通过。
- 发行：`releases/v0.11.0/` 提供 app-only 与 2 MB factory 固件、`FLASHING.md`、配套上位机（未改动的同一构建重命名）与 `SHA256SUMS.txt`；详见 [docs/v0.11.0-info-bar-redesign.md](docs/v0.11.0-info-bar-redesign.md)。

## v0.10.0（2026-12-27）双相册 UI：信息栏相册、真实农历与设置切换

- 设备：保留原全屏相册（raw 1-bit 直接屏显，源图/暂停角标逐像素回归通过）；新增信息栏相册——顶部两行时间/日期/星期+真实农历（HKO 官方 1901–2100 年表压缩，支持闰月/跨年），左侧竖排温湿度（无效 `--`），右侧 328×246 画布 0.82× 最近邻完整显示 400×300（不裁剪）。空相册/无效 BMP 提示仅占右侧区域。
- 设置：前6项保留；新增第7项“相册 UI”在“全屏相册/信息栏相册”间切换并写入 NVS `photo_ui`（默认0=全屏）；实测切换、重启保持、中英文界面、翻页/暂停/自动轮播与实时模式切换。
- 协议：`photo.status` 新增 `uiMode`；`photo.config` 保留只带 `interval` 的旧调用，并支持可选的数字 `uiMode`（0/1；非法返回 `bad_ui_mode`）或仅改 `uiMode`。上位机无需改动；兼容旧构建沿用 v0.9.1。
- 发行：`releases/v0.10.0/` 提供 app-only 与 2 MB factory 整机两场景固件、`FLASHING.md`、配套上位机（未改动的 v0.9.1 构建重命名）与 `SHA256SUMS.txt`；详见 [docs/v0.10.0-dual-photo-ui.md](docs/v0.10.0-dual-photo-ui.md)。

## v0.9.1（2026-12-26）刷新稳定性修复

- 设备：告警 I2S 由默认 4 槽/6×240 DMA 改为仅输出的立体声 2 槽/3×160 DMA，缩小任务栈与合成块；启动空闲内部堆增加约21 KB，修复首次之后 TLS `-32512 memory allocation failed` 导致的 NetworkError。实测后续自动周期与手动全量/左右卡刷新两路均 Fresh。
- 上位机：修复余额卡“立即刷新”按钮 C#5 循环闭包捕获 i（循环结束后i=2）导致 `Slots[2]` IndexOutOfRange；改用逐卡 idx 并校验槽位0/1。
- 发布补充：`releases/v0.9.1/` 同时提供 app-only（已有兼容板，写 `0x10000`）与 factory 2 MB 整机镜像（空白/分区不确定板，写 `0x0000`，清内部 NVS）以及 `FLASHING.md`（ESP Flash Download Tool / esptool 步骤）；详见 [docs/v0.9.1-refresh-memory-fixes.md](docs/v0.9.1-refresh-memory-fixes.md)、[releases/v0.9.1/FLASHING.md](releases/v0.9.1/FLASHING.md)。v0.9.0 报告保留历史。

这是按《方案设计 v1.1》推进的工程（**v0.8.1：Windows 单文件上位机新增 WiFi 扫描/快速配网窗口；设备端新增 2.4GHz 扫描、WiFi 状态/连接结果与安全配置协议，支持加密网络和开放网络，配网后自动重连/校时/刷新两路余额**。v0.8.0 已有 Dashboard 同级的单色相框主界面：400×300 1-bit 标准 BMP、自动轮播/手动上一张下一张/暂停、SD 帧缓存；上位机图像识别、EXIF、任意角度旋转（1° 步进）、可调裁剪、黑白抖动预览、USB 分块上传，以及 `/sdcard` 任意目录文件管理（浏览/新建/上传/下载/重命名/递归删除）均保留**。v0.7.0 的多 Key Profile/本地密钥管理、v0.6.2 的 26×46 七段主卡、xixiapi 主卡到分、30 秒温湿度连续日志/环境历史大屏/曲线/分页日志均保留；剩余功耗/续航优化留到最后）。v0.1.1 修复 USB CDC 串口反压卡顿；v0.1.2 完成真实 Wi-Fi/SNTP/两路余额验证并修正证书链和金额精度；v0.2.0 加入详情页、七段大号余额、真实按键刷新接线和离线 CACHE 降级；v0.3.0 完成中文字库与设置页；v0.4.0 加入独立线程、TF 卡 JSONL 事件历史和硬上限滚动；v0.5.0 加入 OTA、自检回滚和最终网络验收；v0.6.0 完成主卡视觉收尾与温湿度连续记录/曲线/日志页；v0.6.1 根据物理复核反馈加粗主卡七段/拉开数字间距；v0.6.2 再按反馈加大单字字宽并将 xixiapi 主卡显示到分（详情/日志仍保留精确值）。目标是一台离线的桌面仪表：ESP32-S3 自己完成本地时间、温湿度、电池、USB 配置和云端余额轮询。

![v0.8.0 相框主界面：设备实机 I1 帧回读](docs/v0.8.0-photo-scenic.png)

*上图为 v0.8.0 相框主界面从设备 USB `snapshot` 回读的真实 400×300 I1 帧：上位机把 900×700 风景 JPEG 自动居中裁剪、Floyd–Steinberg 抖动成1-bit BMP，经 CRC/分块上传到 `/sdcard/ai-dash/frames/` 后由固件直接显示。*

![v0.8.0 相框与 SD 文件管理上位机](docs/v0.8.0-photo-manager.png)

*v0.8.0 上位机：左侧图片编辑/黑白预览/上传状态，右侧设备 SD 任意目录列表与文件工具。JPG 自动识别为900×700、无EXIF旋转；预览是最终1-bit。另见 [旋转15°/缩放150%/有序抖动预览](docs/v0.8.0-photo-editor-rotated-crop.png)、[EXIF方向6识别](docs/v0.8.0-photo-exif6-detected.png)、[旋转后的设备实机帧](docs/v0.8.0-photo-portrait-rotated.png)、[暂停角标](docs/v0.8.0-photo-paused.png)、[空相册提示](docs/v0.8.0-photo-empty.png)。完整v0.8.0报告： [docs/v0.8.0-photo-frame-file-manager.md](docs/v0.8.0-photo-frame-file-manager.md)。*

![v0.8.1 WiFi 扫描与快速配网窗口（真实 SSID/IP 已像素化脱敏）](docs/v0.8.1-wifi-success.png)

*v0.8.1：主窗口“WiFi 配网”打开独立工具窗，由设备 2.4GHz 扫描、选择/输入 SSID、隐藏密码框或粘贴；密码不落盘，保存后等待设备连接并反馈成功/失败。另见 [扫描窗口](docs/v0.8.1-wifi-scan.png)、[失败提示](docs/v0.8.1-wifi-failure.png)、[主窗口入口](docs/v0.8.1-host-main.png)、[v0.8.1 报告](docs/v0.8.1-wifi-provisioning.md)。*

*历史对照：[v0.6.2 Dashboard](docs/v0.6.2-dashboard-zh.png) · [v0.6.1 可读性](docs/v0.6.1-dashboard-readability.md) · [环境历史中文](docs/v0.6.1-env-history-zh.png) / [English](docs/v0.6.0-env-history-en.png) · [v0.6.0 环境报告](docs/v0.6.0-ui-env-history.md) · [v0.3.0 中文设置/详情](docs/v0.3.0-i18n-settings.md)。*

## 已实现

- **WiFi 扫描与快速配网（v0.8.1，本轮）**：上位机新“WiFi 配网”窗口（`WifiManagerForm.cs`，与账号/相框工具同一单文件 EXE）打开即由设备扫描2.4GHz网络，按SSID去重保留最强RSSI并降序显示（SSID/信号/信道/加密，最多16）；选中或手输隐藏SSID，密码默认隐藏、可临时显示/从剪贴板粘贴；SSID 1–32 UTF-8字节、密码空（开放）或8–63可见ASCII/64位十六进制。用户确认覆盖后写入设备；窗口轮询状态显示正在连接/上次成功/失败，成功显示IP/RSSI，失败明确提示（不自动回滚旧凭据）。设备新增 `wifi.status / wifi.scan / wifi.set`，netTask 串行扫描/连接；`lastResult`保留最近一次连接结果（设备仍按需关闭射频）；WiFi密码只在写入USB时出现，保存后密码框清空，不回显/不写PC日志或注册表。开放网络支持已编入固件但未用开放AP实机测试。详见 [docs/v0.8.1-wifi-provisioning.md](docs/v0.8.1-wifi-provisioning.md)。
- **单色相框主界面与 SD 任意文件管理（v0.8.0）**：新相框页与 Dashboard 同属第一层级，入口为 Dashboard `KEY` 长按→设置第6项“单色相框”→`BOOT` 短按。相框图片模式绕过 LVGL 直接向 ST7305 输出 400×300 I1帧；`KEY` 短按上一张、`BOOT` 短按下一张、`BOOT` 长按暂停/继续（暂停角标）、`KEY` 长按返回 Dashboard。仅读取 `/sdcard/ai-dash/frames/*.bmp`，按文件名字典序循环；空相册/无TF/无效BMP/损坏有中英文提示页；图片变化自动重载当前帧/空相册。帧格式为标准400×300 1-bit BMP（62 B头/调色板 + 300×52 B行，固定15,662 B；index0黑/index1白，底部向上），单张约15 KB；固件校验文件长度、BMP头、DIB、尺寸、1bpp、压缩、调色板与像素行，拒绝无效文件。轮播间隔由上位机写入 NVS `frame_s`（默认60秒；0仅手动；支持30/60/300/900/3600秒），实机验证30秒自动切换。
- **v0.8.0 串口文件/相框协议与传输**：扩展现有 `@@AQM` JSON：`fs.list/fs.free/fs.mkdir/fs.remove/fs.rename`，`fs.put.begin/chunk/end/abort`（384 B原始块→Base64；设备写同目录 `.aqm-tmp-*` 临时文件，重复序号幂等、逐块追加、整文件CRC32、BMP校验、原子rename；30秒无操作自动清理）；`fs.get.begin/chunk/end`（offset重试、逐块CRC32）；`photo.status/photo.config`。设备允许 `/sdcard` 下任意目录/文件浏览、上传、下载、重命名与递归删除（根目录受保护），同一把 `HistoryLog` SD互斥锁协调日志/相框/文件操作；上传下载均先校验/临时文件。上位机“相框 / 文件”窗口通过同一 COM 连接管理；本轮实测了 BMP、任意文本上传/改删除、目录创建/递归删除、下载校验、空相册与30秒轮播。
- **v0.8.0 上位机图片处理**：扩展同一单文件 `AIQuotaKeyManager.exe`（新增 `PhotoManager.cs`，仍C#5/.NET 4.8无第三方库）。GDI+读取 JPEG/PNG/BMP/GIF/TIFF，自动显示原始格式/宽高/EXIF方向(1–8，已应用)/透明通道；透明区白底合成。默认按原方向cover居中裁剪到4:3，竖图默认不旋转；旋转 NumericUpDown 支持 -180..180°、步进1°，±90°按钮、水平/垂直翻转，可选“竖图自动90°”（下次载入时生效）；预览拖动平移、滚轮缩放、裁剪缩放100–1200%；自动色阶、亮度/对比度/阈值/反相、Floyd–Steinberg/Atkinson/有序4×4/阈值四种单色算法，实时1-bit预览；输出标准BMP并上传。
- **v0.8.0 串口稳定性**：大 JSON 块触发 HWCDC 默认256B RX溢出；固件将 `Serial.setRxBufferSize(4096)`、行缓冲扩至1024 B、`SerialConsole::poll`每轮最多读4096 B；上位机长请求按64 B分包+4ms节流，实机最终上传15662B全部CRC通过。
- **显示底座**：ST7305 的 400×300、1 位、横屏输出；README 中的 2×4 块打包、整帧 15,000 B、TE 上升沿同步、发送模式；实测 TE 周期约 **58 ms**。
- **多 Key Profile 与本地管理上位机（v0.7.0）**：NVS `aiqm` 最多 16 个 Profile（id 1..16；DeepSeek 或 xixiapi），每个有独立 Key、别名、独立上次成功缓存；`s0/s1` 两槽均可绑任意 Profile。旧 v0.6.2 两 Key/缓存自动迁移为左 DeepSeek、右 xixiapi。JSON 管理协议以 `@@AQM ` 行前缀收在 USB 串口（`hello/list/add/update/delete/bind/refresh`），响应不含 Key；旧 `key/clear key/status/poll` 保留并映射到 Profile（旧 `clear key` 清该 provider 全部账号，`poll left|right` 新增）。Windows 上位机 `tools/key_manager/AIQuotaKeyManager.exe` 为 C#5 WinForms .NET Framework 4.8 单文件，无安装/不联网/不把 Key 落盘或回显（密码框），支持中文别名/换 Key/删除确认/左右卡绑定与立即刷新；别名限 ASCII+323 个内嵌画面字形。详见 [docs/v0.7.0-key-profile-manager.md](docs/v0.7.0-key-profile-manager.md) 与发布哈希。

- **LVGL 9.3.0 原生 I1 界面**：400×300 整帧画布，七段式时分秒、日期/星期、实时温湿度、电池估算、两张余额卡、焦点边框、页脚手提示、入场规则线伸展与几何回弹。没有使用 Bayer 抖动。
- **余额详情页（v0.2.0）**：DeepSeek 与 xixiapi 各有独立详情页，显示来源名、可用/缓存/鉴权失败/离线状态、最后成功时间、来源 URL 与数据说明。金额使用 20×36 像素七段大号数字（6 位整数 + 6 位小数格），不补虚假尾零；非数字/超长回退文本。帧回读见 [DeepSeek 详情](docs/p2-detail-deepseek-v0.2.0.png) 与 [xixiapi 详情](docs/p2-detail-xixiapi-v0.2.0.png)。
- **中文界面与设置页（v0.3.0，v0.6.0 扩至 188 字符）**：工程内嵌 `ui_font_12/14/16.c`（由 `Deng.ttf` 对界面字符子集生成，4bpp；v0.8.0 为 350 个非 ASCII 字形含别名与相框文案 + ASCII），默认简体中文，可切 English。Dashboard **长按 KEY** 进入设置页；`KEY` 短按选择、`BOOT` 短按调整、时区项 `BOOT` 长按 -30 分、`KEY` 长按返回。设置项：界面动画开关、语言、固定 UTC 偏移（±30 分步进、默认 +08:00）、轮询间隔（5/10/15/30/60 分钟，默认 15）、清凭据（二次确认，保留偏好）、单色相框入口（v0.8.0）。详见 [docs/v0.3.0-i18n-settings.md](docs/v0.3.0-i18n-settings.md)。
- **板载外设**：PCF85063 读取 UTC（带年份有效性和 OS 标志检查）、SHTC3 原始读数（**不套用现成示例的 −4 ℃ 偏移**）、ADC1_CH3 的 1800 mV 级电池电压估算（静置曲线 + 慢滤波）。
- **BOOT/KEY**：35 ms 消抖、短按/长按 1.2 s；上电时按住的键不会成为点击。Dashboard：KEY 短按在 DeepSeek / xixiapi / 温湿度 三个焦点间循环，KEY 长按进入设置页；BOOT 短按打开焦点来源的详情页，或在温湿度焦点打开环境历史大屏；BOOT 长按仍是一次全量刷新。环境历史页：KEY 短按或长按返回 Dashboard，BOOT 短按切换 1 小时/6 小时/12 小时窗口，BOOT 长按翻下一组 3 条采样日志。详情页：KEY 短按返回 Dashboard，BOOT 短按排队刷新该来源（单源），BOOT 长按刷新全部。设置页：KEY 短按下一项，BOOT 短按调整/确认，时区项 BOOT 长按 -30 分，KEY 长按返回 Dashboard。主循环消费 `takeRefreshRequest()` / `takeSettingsAction()` / `takeClearCredentialsRequest()`，不再有只显示提示不执行的空接线。
- **掉电保存与离线降级**：内部 NVS `aiqm` 保存 Wi-Fi、Profile 表（最多 16 个独立 Key/别名/缓存记录）、槽绑定、轮询间隔、语言（`lang`）、入场动画（`anim`）、时区（`tz_min`）；重启后未刷新的成功余额显示为 `CACHE`（管理协议 `cached`），直到新值覆盖或密钥被更换/清除。v0.7.0 起在线清空 Wi-Fi/取消网络任务、换 Key/切换 Profile 时，旧余额按槽/Profile 丢弃或降为缓存，不显示到新账号；鉴权失败保留原缓存并显示鉴权失败；`NetEvent.configVersion` 丢弃旧配置的在途响应。设置页“清凭据”清 Wi-Fi、所有 Profile/Key/缓存与绑定，保留偏好。
- **基础 HTTPS OTA 与失败回滚（v0.5.0）**：USB 串口 `ota <https清单URL>` 由独立网络任务下载到**非活动 3 MB 槽**，不碰 NVS/TF 卡；清单要求严格更高的 `a.b.c` 版本、精确 size、SHA-256；HTTPS 在生产固件使用 ESP-IDF 内置 CA bundle，不关闭校验，不跟随重定向。下载长度必须与清单一致，流式 SHA-256 一致才 `esp_ota_set_boot_partition`；失败不改启动槽。新固件 `PENDING_VERIFY` 时需通过解析器/板/面板/UI/NVS/网络 worker 自检并稳定跑 3 秒才标 `VALID`，失败由 bootloader 回滚上一有效槽。Dashboard 页脚显示 OTA 进度/失败；`ota status` 给出槽/状态/进度。实机验证正常升级、错误 SHA 中止、自检失败自动回滚、慢速写入中途复位恢复；详见 [docs/v0.5.0-ota-rollback.md](docs/v0.5.0-ota-rollback.md)。
- **Dashboard 主卡大号七段与视觉收尾（v0.6.0 → v0.6.2）**：余额卡去掉16 px文本，主金额改为单对象自定义绘制的七段数字。物理复核 v0.6.0 后反馈宏观可读性差，v0.6.1 加粗至16×40/4 px笔画/1 px内部缝/3 px字距并得到“明显提升”反馈；**v0.6.2 再按用户要求加大单字字宽：主字型 26×46 px、6 px笔画、1 px内部缝、4 px字符间距、右对齐**。常规 ≤6字符（如`7.08`、`12.19`、`999.99`）使用此字型（6字符宽157 px≤160）；7–8字符回退20×46/4 px/2 px间距，9字符回退16×46/3 px/2 px，10–13字符回退12×46/2 px/1 px，保证完整不越界。**xixiapi（API中转站）主卡按用户授权四舍五入到分显示**（本次真实 `12.18952`→`12.19`），从而常规只需4–5位；DeepSeek保持原2位；原始精度仍完整保存在模型、详情页（回归截图仍显示`12.18952`）、缓存和TF日志，主卡舍入不写回。上方独立币种标签/分隔线/页脚与两卡焦点保留。详见 [docs/v0.6.2-dashboard-wider-digits.md](docs/v0.6.2-dashboard-wider-digits.md)、[v0.6.1阶段报告](docs/v0.6.1-dashboard-readability.md) 与 [v0.6.0功能报告](docs/v0.6.0-ui-env-history.md)。
- **温湿度连续采样、历史曲线与日志查看（v0.6.0）**：每 **30 秒**把 SHTC3 成功读数写入同一个 JSONL 文件，`ev:"env"` 字段 `epoch, temp_c, rh, ok`（采样周期 30 秒；失败仅写 `ok:0`，不造数）；30 秒→120 条/小时，单条约 106 B（约 12.7 KB/小时、0.30 MB/天，和既有事件共享 10 MiB 两段上限）。环境历史页从 `/sdcard/ai-dash` 读新旧段尾部（各 ≤256 KiB，PSRAM 临时缓冲、不占内部堆）解析最近 ≤1,440 条（即 12 小时）进 PSRAM 环形缓存；大屏显示大号时钟/当前温湿度、温度与湿度两条自动量程曲线（最多 140 个重采样点，中文/English）、时间轴、以及每页 3 条分页日志；上电/重新进入会从 TF 重载，页面打开期间新采样实时追加；`log read cur|old` 仍可看原始 JSONL。内部空闲堆约 127 KB，较 v0.5 只少约 5 KB（环境环已移 PSRAM）。
- **TF 卡事件历史日志（v0.4.0）**：SDMMC 1-bit（CLK38/CMD21/D0-39、20MHz）挂载 `/sdcard`；后台 `historyLog` 线程写 `/sdcard/ai-dash/history.log`（当前段）和 `history.1.log`（上一段），每段 5 MiB、合计硬上限 10 MiB，超限滚动删旧段；事件级 JSONL 记录启动、Wi-Fi、SNTP、余额状态/数值、设置修改、清凭据、admin 操作；不含 Key/密码/认证头/IP/MAC；队列不阻塞 UI，实测 102000 行压力写入 42.8 s 内 `dropped=0`，总占用峰值 10,404,324 B < 10,485,760 B。详见 [docs/v0.4.0-tf-history.md](docs/v0.4.0-tf-history.md)。
- **USB 串口配置台**：输入命令写 NVS、清配置、查询掩码状态、排队刷新、手动 bring-up 校时、回读帧缓冲、日志状态/读取/清理。不向串口打印 API Key 或密码；TF 事件日志也不记录任何凭据。
- **串口反压不再阻塞界面**：`Serial.setTxTimeoutMs(0)` 使 HWCDC 环满时立即返回短写，调试日志可丢但不拖住 UI；只有显式 `snapshot` 使用分块、带 1.5 秒无进展上限的输出。心跳新增 `loopMax` 供回归；实测主机 30 秒不读时仍逐秒刷新、无秒级主循环冻结。详见 [docs/serial-backpressure-fix-v0.1.1.md](docs/serial-backpressure-fix-v0.1.1.md)。
- **网络底座**：独立 `netTask`（Core 0）负责 STA 连接、SNTP、HTTPS、两家适配器、退避和手动刷新；UI 只在主循环里消费小型事件，不直接做网络。Wi-Fi/SNTP 等网络窗口结束后关闭射频。
- **HTTPS 与数据解析**：DeepSeek `/user/balance`；xixiapi `GET https://xixiapi.io/v1/usage`（Bearer API Key）；CA 校验、禁止跨主机重定向、响应上限 16 KiB、超时、401/403 暂停自动轮询、指数退避。xixiapi 的信任包含 **WE1 中间证书 + GlobalSign ECC Root CA - R4**，已在实机通过真实请求。金额用 64 位微单位（6 位小数）解析：实测 xixiapi `remaining` 可到 6–7 位小数，不能按两位货币分截断。解析器对 `remaining → quota.remaining → balance`、`unit`、`is_active/isValid`、DeepSeek 的 CNY/USD/赠金/充值/总额做处理。
- **Dashboard 温湿度焦点与历史入口**：Dashboard 焦点由 2 个增至 3 个（DeepSeek / xixiapi / 温湿度）；第三焦点用黑框圈住日期/温度/湿度并显示 `焦点：温湿度`、右下 `KEY 切换 / BOOT 历史`；BOOT 短按进入环境历史页，BOOT 长按仍是全量刷新。历史页的大号数字沿用 `SegView`，曲线用 LVGL `lv_line`（温度、湿度各一条，自动 min/max 缩放并保留最小跨度避免平线贴底）。
- **可重复的离线自测**：启动时解析器 9 个样例全部通过（见 `[selftest] balance parsers: 9 passed, 0 failed`），包括 2026-12-19 实测 xixiapi `remaining=14.995004` 的六位小数样本；不需要网络或真实 Key。

## P1 实测状态与尚未完成

- **DeepSeek 官方真实余额已完成验证**：用你指定的 `API Key\Deepseek AIQuotaMeter API key.txt` 写入设备；官方 `/user/balance` 成功，屏显 `CNY 7.08`，与 PC 同时刻的 `total_balance=7.08, currency=CNY, is_available=true` 一致。此前用无效占位 Key 验证过 HTTP 401 → `AuthError`，现已清除占位并写入真实 Key。
- **真实 Wi-Fi、SNTP、两路余额已完成实机验证**：实连 2.4 GHz Wi-Fi、获得 IP、SNTP 把故意设旧的 RTC 校正；xixiapi `/v1/usage` 成功并显示真实 USD 余额（约 14.55 并持续随使用变化），DeepSeek 官方 `CNY 7.08`；两卡同屏。详见 [docs/p1-live-validation-v0.1.2.md](docs/p1-live-validation-v0.1.2.md) 与 [两路真实余额帧回读](docs/p1-both-balances-live-2026-12-19.png)。
- 物理屏、KEY/BOOT 操作和串口反压已由你在 v0.1.1 现场观察确认正常。**续航、深度省电**仍未完成：当前固件所有任务都在运行，尚未实现/验证 tickless light sleep。
- **基础 OTA 与回滚已完成（v0.5.0）**；尚未做 OTA 签名清单/公钥验签、安全启动、Flash 加密，也不在当前 DIY 安全范围。v0.4.0 升到 v0.5.0 是本次一次性 USB 烧录，后续才可由 v0.5.0 发起 OTA。
- 设置页、中文界面、详情大号金额、Dashboard 大号七段主卡、TF 历史日志/温湿度 30 秒采样、环境历史曲线与分页日志查看均已完成。仍有 `gui` 可选细项（更多系统页面/整体视觉走查）；尚未做温湿度导出或任意事件搜索。
- v0.2.0 边界回归已完成 15 分钟自动轮询、断网/重启 CACHE、在线取消网络降级、xixiapi 401 鉴权失败与恢复。
- **第 3 项受控故障回归（v0.4.0，不改生产源码）**：用本机临时 HTTPS mock + QA 副本验证真实 HTTP 栈：`429→429→fresh` 实测重试间隔约 63.4 s、123.8 s（没有采用响应里的 `Retry-After:1`）；`503→fresh` 约63.6 s；12 s 延迟触发 `HTTPC_ERROR_READ_TIMEOUT(-11)` 后重新从60 s退避约73.5 s再成功；失败期间旧余额保留，成功恢复 Fresh。完整数据与边界见 [docs/v0.4.0-fault-injection-and-soak.md](docs/v0.4.0-fault-injection-and-soak.md)。当前 429/5xx 仍归 `NetworkError`（界面显示离线），未新增独立限流状态。
- xixiapi 是社区/CC Switch 模板与实测交叉确认，不是厂商提供的正式 API 合同；证书中间证书会轮换，未来仍需更新信任包。

## 硬件与工具

- 板子：Waveshare ESP32-S3-RLCD-4.2，ESP32-S3-WROOM-1-N16R8，16 MB Flash、8 MB PSRAM，PCF85063、SHTC3、128 MB FAT32 TF 卡、18650。
- Arduino IDE 2.3.11；`esp32` core **3.3.12-cn**；LVGL **9.3.0**；SensorLib **0.3.1**。没有升级或修改全局库配置。
- 工程使用 ESP32 core 自带的 Wi-Fi、HTTPClient、WiFiClientSecure、Preferences、cJSON；不依赖新的第三方库。
- 引脚见 `config.h`；声音（ES8311/ES7210）不初始化。

### 编译与上传

在 Arduino IDE 中打开 `AIQuotaMeter.ino`，板型按 [准备检查报告](../../Test%20demo/准备检查报告.md) 的 `ESP32S3 Dev Module` 配置。串口用当前枚举出的端口，**不要写死 COM 号**。Windows 密钥/相框管理上位机源码在 `tools/key_manager/`，运行该目录的 `build.ps1` 可用系统 .NET Framework csc 重建 `AIQuotaKeyManager.exe`。

CLI 示例（PowerShell；`--build-path` 用纯 ASCII 临时目录可避免中文输出路径下链接器报找不到 `.elf`）：

```powershell
$cli = 'E:\Software\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe'
$fqbn = 'esp32:esp32:esp32s3:UploadSpeed=921600,USBMode=hwcdc,CDCOnBoot=cdc,MSCOnBoot=default,DFUOnBoot=default,UploadMode=default,CPUFreq=240,FlashMode=qio,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,DebugLevel=none,PSRAM=opi,LoopCore=1,EventsCore=1,EraseFlash=none,JTAGAdapter=default,ZigbeeMode=default'
$build = Join-Path $env:TEMP 'aiquota_meter_build'
& $cli compile --fqbn $fqbn --build-path $build --warnings default (Get-Location)
& $cli upload -p COM3 --fqbn $fqbn --input-dir $build   # COM3 仅为本次枚举值
```

构建时当前版本（v0.8.1）：`Sketch uses 1,710,287 bytes (54%)`，全局变量 `143,608 bytes (43%)`；发布 bin **1,710,432 B**。v0.8.0 当时为 1,705,691 B / bin 1,705,840 B / 全局 142,928 B；v0.7.0 为 1,681,619 B / bin 1,681,760 B / 全局 140,536 B；v0.6.2 为 1,616,087 B（51%）/ bin 1,616,240 B；v0.6.1 为 1,615,819 B / 1,615,968 B bin；v0.6.0 为 1,615,771 B / 1,615,920 B bin；v0.5.0 为 1,599,863 B / 全局 137,200 B。LVGL 首次全量编译需要一两分钟；增量很快。

### USB 串口配置

115200 baud，一行一条命令。**参数用百分号编码**（空格 `%20`、`@` `%40`、`%` `%25`、`#` `%23`；字符串中的 `+` 按普通加号处理，不表示空格）。不要在日志或聊天里贴真实 Key。

| 命令 | 作用 |
|---|---|
| `help` | 帮助 |
| `status` | 显示 Wi-Fi/两家 provider 是否有 Key、账号数、两槽绑定 id 和轮询间隔，不回显秘密 |
| `wifi <编码后的SSID> <编码后的密码>` | 写入 NVS，并让网络任务按新配置连接 |
| `key deepseek <编码后的Key>` / `key xixiapi <编码后的Key>` | 兼容旧台：更新该 provider 首个 Profile（无则新建并绑定空槽）；多账号请用上位机的 `@@AQM add` |
| `clear key deepseek` / `clear key xixiapi` | 兼容旧台：删除该 provider 的**全部** Profile/Key/缓存并解绑；Wi-Fi 保持 |
| `clear wifi` | 删除 Wi-Fi 两项；Key 保持 |
| `poll deepseek` / `poll xixiapi` / `poll all` / `poll left` / `poll right` | 让绑定该 provider 的槽或指定槽尽快刷新 |
| `time <Unix UTC 秒>` | **仅 bring-up**：手动写 RTC 并让系统时间有效；正常应使用 SNTP |
| `snapshot` | 输出 `AQMFRAME1`…`AQMEND` 的 30,000 个十六进制字符（诊断用；请保持主机在读，否则 1.5 秒无进展会自动中止） |
| `simkey key` / `keylong` / `boot` / `bootlong` | **仅回归 QA**：通过正常 Ui::handleKey 入口注入一次 KEY/BOOT 事件，用于没有物理按压时测试导航/刷新/设置（不绕过串口配置权限） |
| `log status` / `log flush` / `log clear` | 查看 TF 日志分段/旋转/丢弃/队列；请求 flush；只删除 `ai-dash` 两段日志（不删凭据和偏好） |
| `log read cur\|old [bytes]` | 读取当前段/旧段尾部最多 2048 B 供检查 |
| `log qa <n>` | **仅回归 QA**：后台追加 n 条合成 `qa` 行用于滚动压力测试 |
| `ota <https://.../manifest.json>` | 从 HTTPS 清单触发 OTA（不再询问确认；请确认清单版本/SHA/URL 可信）；下载/校验期间不要断电；失败旧固件继续运行 |
| `ota status` | 显示当前固件版本、运行槽及其 offset/OTA state、下一更新槽/大小、busy/stage/percent；不清除/修改状态 |
| `@@AQM <json>` | 上位机管理协议一行请求；WiFi `wifi.status / wifi.scan / wifi.set {ssid,password}`（响应永不含密码）；账号 `hello/list/add/update/delete/bind/refresh`，相框/文件 `photo.status/photo.config` 与 `fs.*`；响应为 `@@AQM {...}` 且绝不返回 Key；详见 docs/v0.7.0-key-profile-manager.md、docs/v0.8.0-photo-frame-file-manager.md |
| `photo enter\|exit\|next\|prev\|pause\|status` | v0.8 QA/诊断：进入/退出相框、手动翻页、暂停或查询相框状态（普通用户可走设置页与实体键） |

例如：`wifi MyHome%20WiFi p%40ssw0rd`。Windows PowerShell 可用 `[uri]::EscapeDataString($s)` 编码。

测试时需要避免用脚本同时拉高 DTR/RTS（可能让 USB-Serial/JTAG 复位进 ROM 下载模式）；普通打开串口读写或 Arduino 上传工具的 RTS 复位可以恢复。

### 当前设备状态（v0.8.1 实机验证结束）

- 已烧录 **v0.8.1**（app0）；升级保留 v0.8.0 的账号/真实 Key/缓存/别名：`accounts=2 max=16 slot0=#1 slot1=#2`，两路 Fresh；没有重置 NVS、没有清 Wi-Fi/日志/相框。最终回到 Dashboard，`photo status page=0 active=0 paused=0 interval=60s`。
- 配网验证：`wifi.status` 初始可见已配置状态/最近成功 IP；`wifi.scan` 实机返回附近 2.4GHz 网络（首次13条原始结果→上位机去重显示；后续扫描随环境变化）。上位机真实窗口用当前有效 WiFi 密码（从剪贴板粘贴，不显示/不落盘）保存并连接成功，约数秒后两路 provider 重新 Fresh；随后用不存在的 SSID/错误密码验证约20秒失败路径及红色提示，再用既有本地恢复脚本还原原 WiFi（`net` 日志后续连接成功、SNTP对时、两路 Fresh）。本轮没有改变你原有网络/账号/相框内容。
- 最终相框目录 `/sdcard/ai-dash/frames/`：验收时留下的两张样例在你随后的使用中已由你自行更换为另外两张 BMP；最新 `v0.8.1-final-state.txt` 只记录数量/大小并脱敏文件名/SSID/IP。v0.8.0 相框功能、BMP规格与截图证据保持原样。
- 最终 `ota status`：`fw=0.8.1 running=app0 offset=0x10000 state=-1 next=app1 next_size=3145728 busy=0 stage=idle percent=0`；`status`：`wifi=SET deepseek=SET xixiapi=SET poll=300s`、`prefs lang=zh anim=on tz=UTC+08:00`。最终日志只读状态 `log state=mounted current=545345 old=0 rotations=0 dropped=0 queued=0 qa=0`（约22:00；环境仍每30秒写）；随后串口/上位机均关闭，COM3释放。
- v0.8.1 证据（对真实 SSID/IP 已像素化脱敏）：[配网成功](docs/v0.8.1-wifi-success.png)、[失败提示](docs/v0.8.1-wifi-failure.png)、[扫描列表](docs/v0.8.1-wifi-scan.png)、[主窗口 WiFi 入口](docs/v0.8.1-host-main.png)、[最终只读状态（脱敏）](docs/v0.8.1-final-state.txt)、[完整 v0.8.1 报告](docs/v0.8.1-wifi-provisioning.md)。
- 可烧录固件：[releases/v0.8.1/AIQuotaMeter-v0.8.1-esp32s3.bin](releases/v0.8.1/AIQuotaMeter-v0.8.1-esp32s3.bin)，**1,710,432 B**，SHA-256 `fa9ae7d79409b4a8ef487f2c3ea355abfb6c5e8b8318cca8694c24a95c25f413`；Windows 上位机（账号管理+相框/文件+WiFi配网）：[AIQuotaKeyManager-v0.8.1.exe](releases/v0.8.1/AIQuotaKeyManager-v0.8.1.exe)（162,816 B，未签名）、[源码 zip](releases/v0.8.1/AIQuotaKeyManager-v0.8.1-source.zip)；全部哈希见 [SHA256SUMS.txt](releases/v0.8.1/SHA256SUMS.txt)。
- 历史（v0.8.0/v0.7.0及更早发行/报告保留原样）：[v0.8.0 相框/文件管理报告](docs/v0.8.0-photo-frame-file-manager.md)、[v0.7.0 多 Key/上位机](docs/v0.7.0-key-profile-manager.md)、[v0.6.2 更宽七段/中转站到分报告](docs/v0.6.2-dashboard-wider-digits.md)、[v0.5.0 OTA/回滚](docs/v0.5.0-ota-rollback.md)、[v0.4.0 DIY短稳](docs/v0.4.0-fault-injection-and-soak.md)；更早见 [v0.1 bringup](docs/bringup-v0.1.md)、[v0.3中文/设置](docs/v0.3.0-i18n-settings.md)。

## 工程结构




```text
AIQuotaMeter.ino      setup/loop、采样周期、输入事件、网络事件合并
config.h              板级引脚与常量（单一来源）
app_state.h           界面状态模型和 ProviderState
board.*               PCF85063、SHTC3、电池 ADC、RTC UTC
display_st7305.*      ST7305 SPI3 初始化、像素打包、TE、整帧 DMA
ui.*                  LVGL 原生 I1 显示、SegRun/SegView 七段、Dashboard/详情/环境历史/设置页、曲线与日志分页
ui_font_12/14/16.c    工程内嵌中文字库（Deng.ttf 子集 4bpp，v0.7.0 为 323 个非 ASCII 字形 + ASCII）
ui_label_chars.h      允许的账号别名非 ASCII 字形表（由字库字符集生成；hello.labelChars）
photo_service.*       相框状态机/BMP严格校验/SD帧读取/自动轮播 + 任意SD文件管理、上传下载会话、CRC32/Base64
history_log.*         TF 卡非阻塞事件/环境日志：SDMMC 1-bit、JSONL、env 尾部解析、5MiB×2 滚动、队列
serial_console.*      USB CDC 命令（含 log 状态/读取/清理/QA、simkey 与 @@AQM JSON 管理协议）
config_store.*        NVS 配置、最多 16 个 API Profile/槽位绑定/每 Profile 缓存、旧键迁移、frame_s 轮播间隔
ota_update.*          基础 HTTPS OTA：清单/版本/长度/SHA-256 校验、写入非活动槽
network_service.*     Wi-Fi/SNTP/HTTPS/余额调度、OTA 窗口/进度事件、cJSON 解析器、自测、配置版本过滤
tools/key_manager/    Windows 上位机源码（Program.cs 账号/串口、PhotoManager.cs 相框/文件、WifiManagerForm.cs WiFi配网，C#5）、app.ico、build.ps1、使用说明
tests/fixtures/       真实响应脱敏夹具（xixiapi、DeepSeek）与说明
trust_roots.h         DeepSeek 的 DigiCert Global Root G2；xixiapi 的 WE1 中间证书 + GlobalSign ECC Root CA - R4
docs/                 实机帧缓冲快照、bringup 记录
THIRD_PARTY*/         归属说明和许可证文本
```

### 下一步（按 v1.1 里程碑）

1. 第 4 项（最后一项主线）：常亮走时约束下的功耗测量/优化与续航结论；
2. 可选后续：物理拔卡/换卡/写入中断电专项、429/5xx 独立状态文案、OTA 签名清单/公网托管验收、环境日志导出/清空入口。

## 凭据注意事项

你提供的 `API Key` 目录是明文凭据，已由工作区根 `.gitignore` 忽略；不要提交、截图或发到聊天。板内 NVS 也按当前设计为明文凭据，强防拆需求另有 Flash Encryption/安全启动决策。

## 归属

ST7305 初始化/像素布局参考了同一块屏已验证的 QuotaFrame RLCD 4.2 目标和 Waveshare 工厂驱动。许可与修改说明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

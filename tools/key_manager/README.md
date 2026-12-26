# AIQuotaMeter 密钥管理器、单色相框、WiFi 配网与余额守护（v0.9.1）

本地 Windows 单文件 WinForms 上位机（.NET Framework 4.8，C#5 源码），用于通过 USB 串口管理 AIQuotaMeter 的多账号 Profile、两张余额卡绑定、单色相框、SD 文件、WiFi 配网，以及 v0.9.0 的**余额守护**（阈值/鉴权/可用天数/过期告警、提醒设置、确认和试听）。

## 运行

- 直接运行 `AIQuotaKeyManager.exe`；不需要安装 .NET（Windows 10/11 已带 .NET Framework 4.8）。EXE 未签名，首次可能遇到 SmartScreen 提示，请自行核对发布 SHA-256。
- 上位机自动枚举 COM 口并尝试连接上次端口（第一次选最靠前的口）。若被 Arduino 串口监视器占用，请先关闭它；若刚烧录/复位设备，等几秒再点“连接”。
- 主窗口需要设备固件 **v0.7.0 或更新**（握手 `proto=1`、`hello.fw`）；相框/文件需 v0.8.0+，WiFi 配网需 v0.8.1+，余额守护需 v0.9.0+。旧固件打开新窗口会提示不支持。
- 只访问本机 USB 串口，不联网；配置只写设备 NVS；本机仅保存上次串口号到 `%APPDATA%\AiQuotaMeterKeyManager\settings.txt`，不含 Key。
- 不默认显示原始串口日志；普通调试日志忽略，只解析 `@@AQM ` 响应行。

## 常用流程

1. **连接**：顶部选串口 →“连接”。状态显示 `● 已连接 · v0.7.0`。
2. **新增**：右上“＋ 新增账号” → 选 DeepSeek / xixiapi → 可留空别名或输入别名 → 粘贴 API Key → 保存。保存成功后，该账号会出现在左侧列表。
3. **给卡片绑定**：底部“左余额卡 / 右余额卡”下拉中选账号（或“未绑定账号”）。下拉改变即绑定，随后自动请求刷新；设备的新余额异步显示在列表和槽位摘要，状态会从查询中变正常/Key 无效等。
4. **改名/换 Key**：在列表点选账号。别名框可改（无需重输 Key）；API Key 留空=不变，粘贴新 Key=替换并清除该账号旧缓存。点击“保存修改”。Key 不会从设备回读，永远不在文本框回显旧值。
5. **删除**：选中账号 →“删除账号”→ 确认。会删除该 Profile、Key、缓存并解除它占用的左/右卡；其他账号和 Wi-Fi 不动。
6. **测试连接/刷新**：卡片摘要右侧“立即刷新”或编辑区“立即刷新”（已绑定时）会把该槽排队刷新。

## 界面语义

- 账号 = 一个 API Key 与别名。左、右余额卡各自可绑定任意账号，不限定 provider；同一账号允许被两卡同时使用。DeepSeek / xixiapi 类型创建后不可改（需要不同类型请新建）。
- “最近成功余额（原始精度）”：显示该 Profile 持久化的最后成功值；xixiapi 可能为 6 位小数，不会显示成主卡的取整值。
- 状态：正常=最新成功；缓存=只有历史成功值；查询中；等待；Key 无效（401/403；自动轮询暂停，换 Key 或手动刷新恢复）；网络异常；响应异常；未配置。`缓存` 不会冒充正常余额。
- 别名最多 23 个 UTF-8 字节（约 7 个汉字）；为让 400×300 屏幕内嵌字库能显示，中文仅允许设备 `hello.labelChars` 返回的 350 个字形（常用字如：备用、新、旧、测试、账号、余额、小王、公司、家庭等），英文/数字均可。上位机会在保存前拦截不支持的字符，避免屏幕出现方框；留空自动生成 `DeepSeek N` / `xixiapi N`。
- 切换/重绑后旧 Profile 的同槽余额不显示在新账号上；换 Key 立刻丢弃该 Profile 旧缓存；旧的在途网络响应由固件配置版本丢弃。

## Key 与隐私边界（重要）

- 设备按既定方案信任共用：NVS `aiqm` 明文存 Key；没有 PIN、加密库、安全启动或云端托管。拿到设备/Flash 可提取凭据。
- 上位机不写日志、不落盘、不访问网络、不把 Key 写入注册表/配置/截图。Key 只在内存中组装成一条 USB JSON 请求发给设备；协议响应永不包含 Key，只返回 `hasKey:true`。
- 密码框使用 `UseSystemPasswordChar`，可点“显示 Key”临时查看当前输入；粘贴和保存成功后输入框清空。剪贴板是 Windows 全局共享的，粘贴后请自行清理剪贴板。
- 只支持官方 DeepSeek `/user/balance` 和 xixiapi `/v1/usage` 两家，不支持自定义 Base URL 或其他中转站。
- 只允许一个上位机实例独占串口（串口本身限制）；关闭窗口/断开即释放 COM 口。

### v0.9.1 修复

- **左右余额卡“立即刷新”按钮**：修复 C#5 循环闭包把按钮事件里的 `i` 捕获为循环结束后的 2，导致 `snapshot.Slots[2]` 越界抛 `IndexOutOfRangeException`（异常在 `RefreshSlotAsync` 的 try 之外，会成为未处理异常弹窗）。按钮事件现使用每张卡独立的 `idx`，并在刷新入口校验槽位为 0/1；绑定账号列表异常时也不会取无效槽位。
- **刷新失败提示**：若因设备外部原因网络失败，仍由设备状态/错误消息显示，不再因上位机越界崩溃。旧固件 v0.9.0 的“刷新无效/TLS 内存不足”设备端问题随 v0.9.1 固件修复。

## 源码与构建

- `Program.cs`：全部界面、串口协议客户端（兼容 C# 5，不依赖第三方包）。
- `app.ico`：内置图标。
- `build.ps1`：系统自带 .NET Framework 的 csc 编译命令，输出本目录 `AIQuotaKeyManager.exe`。在 PowerShell 执行 `./build.ps1`。
- 协议：UTF-8 JSON 行，前缀 `@@AQM `；请求 `{"rid":N,"op":"hello|list|add|update|delete|bind|refresh",...}`；响应同 rid、`ok` 及数据/错误码。`list` 永不返回密钥。
- 依赖：.NET Framework 4.8 的 `System.Windows.Forms`、`System.Drawing`、`System.Web.Extensions`（JavaScriptSerializer）与 `System.IO.Ports`。

## 单色相框与 SD 文件管理（v0.8.0）

主窗口右上角 **相框 / 文件** 会打开共享当前串口连接的第二个工具窗口；需先连接固件 **v0.8.0 或更新**。**WiFi 配网** 窗口需固件 **v0.8.1 或更新**。两部分共用同一个 `AIQuotaKeyManager.exe`，始终是单文件。

### 图片编辑与上传

- 支持本地 **JPEG / PNG / BMP / GIF / TIFF**（GDI+ 首个图像帧）；HEIC/WebP 不在内置解码范围。自动读取像素尺寸、格式、EXIF Orientation（1–8，已应用）、透明通道；透明像素在白底合成。
- 默认按原图方向以 4:3 居中 cover 裁剪到 400×300；**不再自动旋转竖图**（避免把人物旋转横躺）。可选勾选“竖图自动90°”，在**下次载入图片时**对竖图预旋转 90°；旋转 NumericUpDown 可在 -180°..180° 内以 **1°** 步进任意调整，也可用 −90°/+90°。水平/垂直翻转。
- 裁剪：预览区拖动平移取景，滚轮缩放裁剪；也可在“裁剪缩放%”100–1200 调整（100%=能放入旋转后画布的最大4:3裁剪，数值越大取景越紧）；“重置裁剪”恢复居中最大取景。裁剪框始终4:3，输出固定400×300。
- 1-bit 单色预览（非灰度预览）：自动色阶（可关）、亮度 -100..100（步进5）、对比度 -100..100（步进5）、阈值1..254（步进1）、反相；算法 Floyd–Steinberg / Atkinson / 有序4×4 / 阈值文字。输出为真实黑/白像素，所见即传输位图。
- “上传到设备相框”输出标准 **400×300 1-bit BMP**：BMP文件头+40字节DIB，调色板 index0=黑、index1=白，行步长52 B（50 B像素+2 B对齐），文件固定 **15,662 B**。上传目标是界面“设备目录”+“文件名”（默认 `/sdcard/ai-dash/frames`）；设备会再次严格校验 BMP 头、尺寸、调色板和长度，无效则拒绝并清理临时文件。
- 上传分块 384 B 原始数据（Base64 512字符），逐块序号与应答；设备按块追加临时隐藏文件 `.aqm-tmp-*`，整文件 CRC32 匹配且 BMP 校验通过后，以 rename 原子提交；失败/超限/取消/30秒无操作自动清理临时文件。主机在发送长 JSON 时按 64 B USB 包节流；固件 HWCDC RX 队列扩大为4096 B。

### SD 文件管理器（任意目录/文件）

- 右侧路径栏可输入任意 `/sdcard...` 目录并“转到”；“上一级”逐层返回；“刷新”重新枚举。列表显示名称/类型/大小/修改时间；显示卷总容量与剩余空间。
- **新建文件夹**、**上传文件…**（任意本地文件到当前目录，最高128 MiB）、**下载**（任意单个文件到PC，分块CRC校验）、**重命名**、**删除**（文件或空/非空文件夹；文件夹递归删除，有确认框）。双击文件夹进入。
- 允许管理 `/sdcard` 下任意文件和目录（包括日志、MP3、其他文件）；`/sdcard`根目录本身不可删除/重命名。删除系统日志不可恢复；`log clear` 只清 `ai-dash/history*.log`，不触碰 `ai-dash/frames` 相框图片。
- 相框目录仅 `/sdcard/ai-dash/frames/**.bmp` 参与播放，按文件名序（lexicographic）自动轮播；其他扩展名忽略。列表/删除/改名任何目录文件会立即触发相框重载当前图或空相册/无效提示。
- 隐藏的 `.aqm-tmp-*` 文件不显示在列表；断线/超时遗留的临时文件会在新上传开始或设备轮询时清理（超时30秒）。

### 相框按键与入口（v0.8.0）

- 设备 Dashboard：`KEY` 长按进入设置（原行为不变）；设置列表新增第6项 **单色相框**，`KEY` 短按选到该项，`BOOT` 短按进入相框主界面。
- 相框图片页：`KEY` 短按上一张；`BOOT` 短按下一张；`BOOT` 长按暂停/继续（暂停时右上显示小暂停角标）；`KEY` 长按返回 Dashboard。
- 自动轮播间隔由上位机“相框”区域选择后点“应用轮播”写入设备 NVS `frame_s`：关闭（仅手动）、30秒、1分钟、5分钟、15分钟、1小时；默认60秒。也可通过 `photo.config` JSON命令设置0或10–86400秒。轮播图片按文件名升序循环；最后一张后回第一张。
- 相框页是 Dashboard 之外的同级全屏页：图片模式绕开 LVGL，直接向 ST7305 输出400×300 I1帧；空相册/无TF/无效BMP使用提示页；退出后Dashboard按正常LVGL重绘。`snapshot`在图片模式下仍回读当前帧。

### 协议摘要（`@@AQM` 行）

- `fs.list {path,offset}` → 每页最多64条 `entries[]`、`nextOffset`（-1结束）。
- `fs.free` → `total/free` 字节；`fs.mkdir {path}`；`fs.rename {from,to}`；`fs.remove {path}`（递归）；路径必须 `/sdcard` 下规范绝对路径。
- `fs.put.begin {path,size,crc,overwrite}` → `sid,chunk=384`；`fs.put.chunk {sid,seq,data}`（重复seq幂等应答）；`fs.put.end {sid}` → CRC/BMP/原子rename；`fs.put.abort {sid}`。
- `fs.get.begin {path}` → `sid,size,chunk=384`；`fs.get.chunk {sid,offset}` → `data,next,eof,crc(分块),size`，按offset可安全重试；`fs.get.end {sid}`。
- `photo.status` → `interval,active,paused,current,framesDir,width,height`；`photo.config {interval}` → 持久化轮播秒数；设备人类串口命令另有 `photo enter|exit|next|prev|pause|status` 便于QA。

### 构建

- 早期 `build.ps1` 编译 `Program.cs` 和 `PhotoManager.cs`；v0.8.1 加入 `WifiManagerForm.cs`，v0.9.0 再加入 `GuardManagerForm.cs`。始终输出同一个单文件 `AIQuotaKeyManager.exe`，使用 .NET Framework 4.8 自带库，无第三方依赖。
- 上位机源码包同时包含 `PhotoManager.cs`、`WifiManagerForm.cs`、`GuardManagerForm.cs`；`Program.cs` 中 `AqmClient` 的长请求节流为上位机→设备方向，文件下载的大应答由固件分块输出。

## WiFi 快速配网（v0.8.1）

- 主窗口右上角 **WiFi 配网** 打开独立窗口（需设备运行 v0.8.1+）。它复用当前串口连接，不需要电脑自带无线网卡：**扫描由 ESP32 设备在 2.4GHz 上完成**，结果按 SSID 去重、保留最强 RSSI，按信号从强到弱排列；最多16项。
- 打开窗口自动扫描一次；也可点 **扫描附近网络** 重新扫描。列表显示 SSID、信号(dBm)、信道、安全（加密/开放）。选中一项会填入 SSID；也可手动输入隐藏网络名称。
- 密码框默认隐藏；可勾选“显示密码”临时查看，或用 **粘贴** 从剪贴板读入（可含特殊字符，不允许中文/非ASCII密码；显示后输入框会清空）。密码不写入本机配置、日志、注册表或截图，只经 USB 的 `wifi.set` 写入设备并保存到设备 NVS（按既定的可信共用明文模型）。保存后密码框立即清空；Windows 剪贴板是全局共享的，请自行清空。
- 校验：SSID 为 1–32 UTF-8 字节且无控制字符；加密密码为 8–63 个可见 ASCII 字符，或 64 位十六进制；**密码留空表示开放网络**（设备固件 v0.8.1也支持空密码）。加密网络 SSID 若已选中，留空密码会在发送前被阻止。
- 点击 **保存并连接**：若已有配置，会先提示将覆盖原 WiFi。写入后自动轮询设备 `wifi.status`，状态列显示“正在连接/上次连接成功/上次连接失败”，通常数秒到20秒内给出结果；成功后保留最后 IP 与 RSSI，设备仍按需开关 WiFi（用网时连接，其余时间射频关闭）。失败时会明确提示“SSID不可达或密码错误；原配置已被覆盖”，可修改后重试。
- 设备会把 `wifi.status` 结果返回给上位机：`configured, ssid, link, lastResult, rssi, ip, scanning, scanOk, scanVersion, scanCount, scanResults[{ssid,rssi,channel,secure}]`。`wifi.scan` 启动扫描（同时仅一个扫描，OTA/网络任务互斥由 netTask 调度），`wifi.set {ssid,password}` 校验并保存（响应不含密码/不回传密钥）。
- 设备仍只支持 2.4GHz 的 WPA/WPA2/WPA3-Personal 或开放网络；不扫描/不连接 5GHz-only 网络。WiFi 扫描与保存不会清除账号/余额/相框/日志；保存新密码后通过既有网络 worker 重新连接并刷新两路余额。
- 失败/成功实机证据见 `docs/v0.8.1-wifi-success.png`、`docs/v0.8.1-wifi-failure.png`、`docs/v0.8.1-wifi-scan.png`、`docs/v0.8.1-host-main.png`。

### 构建（v0.8.1）

`build.ps1` 现在编译 `Program.cs`、`PhotoManager.cs`、`WifiManagerForm.cs` 三个 C#5 文件。源码 zip 同样包含三者。

## 余额守护（v0.9.0）

- 主窗口右上角 **余额守护** 打开独立窗口（需设备 v0.9.0+）；复用主窗口串口连接，不访问网络、不读取电脑 WiFi/凭据。关闭窗口停止状态轮询，主窗口仍保持连接。
- **全局提醒设置**：自动发声（默认关）、音量0–100%（默认50%）、重复提醒（不重复/30分钟/1小时/3小时，默认1小时）、静音时段（默认开22:00–08:00，HH:MM 格式，支持跨午夜；起止相同=不静音）。静音只抑制声音，屏幕告警照常显示。
- **试听**：可选低余额/可用不足/鉴权与账号异常/数据过期四种短音；试听忽略自动发声开关和静音时段，但使用设备**已保存的音量**（0无声）；未保存的界面修改不会影响已保存设置。
- **每账号规则**：启用此账号告警（含鉴权失败/账号不可用/数据过期）；可选低余额阈值（金额>0、最多6位小数，币种由设备最近数值余额决定）；可选预计可用不足少于1–99天（默认预填3天，需勾选才生效）。未绑定卡片的账号可保存规则但不监控；同一账号绑两卡只算一个告警。
- **告警语义**：低余额阈值严格小于时触发、回升至阈值105%清除；可用天数低于设定触发、回到阈值120%或趋势无效/无消耗清除；鉴权失败、账号不可用独立触发，鉴权失败期间不重复触发数据过期；数据过期阈值自动为 `max(3×轮询间隔,15分钟)`。正常每轮询不重复发声。
- **确认**：任意实体键按下会确认全部当前告警（同时保持原页面按键功能），或点击“全部确认”。确认只抑制后续重复音，不隐藏屏幕告警；恢复后再次越线会重新提醒。已确认/触发状态与最近发声写入设备 NVS，普通重启保留；换 Key、删除账号、清凭据或改规则会清理对应告警状态。
- **趋势估算**：设备从 TF 日志最近 24 小时的 balance Fresh 样本恢复，只统计相邻采样余额下降（充值/返还的上升不计为消耗）；断档超过 `max(2×轮询,30分钟)` 不计入覆盖。至少3个样本、有效覆盖≥6小时且覆盖≥观察跨度50%才有效；`dailyBurn=spent×86400/covered`，预计可用天数=当前余额/日耗。数据不足/无消耗/UNLIMITED/不可用/币种变化时不显示预测。标注“估算/EST.”，不是账单或精度承诺；若两次采样间充值又消耗可能低估消耗。
- **设备屏幕**：Dashboard 告警时卡片标题前缀 `!`、底部显示主要摘要（`! 余额偏低`、`! 约 1.8 天可用`、`! 鉴权失败`、`! 账号不可用`、`! 数据过期`）；详情页新增 `估算日耗 … · 可用约 … 天` 或 `趋势数据不足`，告警时前置原因。正常（未触发规则）时布局不变；告警声音在相框页也会响，不覆盖相片。
- **协议**：`guard.status` 返回 audioOk/timeValid/settings/profiles（规则、绑定、余额缓存的数值、reasons/acked、trend valid/reasonCode/dailyBurnMicros/daysLeftMilli/coveredSeconds/spanSeconds/sampleCount）；`guard.set` 保存全局；`guard.rule {profile,enabled,lowEnabled,lowMicros,currency,runwayDays}` 保存规则并请求设备刷新（低阈值要求和最近数值余额币种一致）；`guard.ack` 确认全部；`guard.test {pattern:low|runway|auth|stale}` 试听。错误码：`invalid_arg / profile_not_found / currency_unknown / currency_mismatch / audio_unavailable / save_failed` 等。响应/日志不含 Key 或 WiFi 密码。
- **上位机验证/诊断**：设备串口文本 `guard status|selftest|ack`；`guard qa trend <id>` 仅用于 QA，向 RAM 注入6小时合成样本（30分钟步进、100→88），重启即恢复日志历史，不写入余额/密钥。`audio status|vol|test|stop` 用于 P1 音频诊断。
- **已知限制**：仅输出声音（ES8311+扬声器），不启用双麦/语音；重复间隔与跨午夜静音逻辑以设备端自测覆盖，真实硬件等待时长仅验证了首次告警/静音抑制；无手机推送。设备音频不可用时视觉告警仍正常；`v0.9.0` 固件兼容旧账号/相框/文件/WiFi 功能。
- **证据**：`docs/v0.9.0-balance-guard.md`、`docs/v0.9.0-guard-trend-qa.png`（趋势行为合成 QA 样本）、设备帧 `docs/v0.9.0-device-*.png`、`docs/v0.9.0-final-state.txt`、[方案草案](../../docs/v0.9.0-balance-guard-plan.md)。

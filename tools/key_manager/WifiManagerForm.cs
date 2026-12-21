using System;
using System.Collections.Generic;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace AiQuotaKeyManager
{
    internal class WifiScanItem
    {
        public string Ssid = "";
        public int Rssi;
        public int Channel;
        public bool Secure;
    }

    internal class WifiManagerForm : Form
    {
        private readonly AqmClient client;
        private readonly System.Windows.Forms.Timer statusTimer = new System.Windows.Forms.Timer();
        private Label connLabel;
        private Label currentSsidLabel;
        private Label stateLabel;
        private Label ipLabel;
        private Button scanBtn;
        private Label scanInfo;
        private ListView networkList;
        private TextBox ssidBox;
        private TextBox passBox;
        private CheckBox showPassCheck;
        private Button pastePassBtn;
        private Button connectBtn;
        private Button closeBtn;
        private Label messageLabel;
        private bool busy;
        private bool statusRefreshing;
        private bool suppressSelection;
        private bool configured;
        private int lastScanVersion;
        private bool lastScanning;
        private string scanSignature = "";
        private List<WifiScanItem> lastItems = new List<WifiScanItem>();
        private string lastSsid = "";

        public WifiManagerForm(AqmClient sharedClient)
        {
            client = sharedClient;
            BuildUi();
            Shown += async delegate { await OnShownAsync(); };
            FormClosing += delegate { statusTimer.Stop(); };
            statusTimer.Interval = 3000;
            statusTimer.Tick += async delegate { await TimerTickAsync(); };
            statusTimer.Start();
        }

        private Font F(float size, FontStyle style = FontStyle.Regular)
        {
            return new Font("Microsoft YaHei UI", size, style);
        }

        private Label AddLabel(Control parent, string text, int x, int y, float size = 9F, Color? color = null)
        {
            Label l = new Label(); l.Text = text; l.AutoSize = true; l.Location = new Point(x, y); l.Font = F(size); l.ForeColor = color ?? Palette.Ink; parent.Controls.Add(l); return l;
        }

        private void BuildUi()
        {
            Text = "AIQuotaMeter WiFi 配网";
            ClientSize = new Size(720, 718);
            FormBorderStyle = FormBorderStyle.FixedDialog;
            MaximizeBox = false; MinimizeBox = false;
            StartPosition = FormStartPosition.CenterParent;
            BackColor = Palette.Bg;
            Font = F(9F);
            ForeColor = Palette.Ink;

            Panel header = new Panel(); header.Dock = DockStyle.Top; header.Height = 64; header.BackColor = Palette.Navy; Controls.Add(header);
            Label title = new Label(); title.Text = "WiFi 配网"; title.AutoSize = true; title.ForeColor = Color.White; title.Font = F(15F, FontStyle.Bold); title.Location = new Point(22, 10); header.Controls.Add(title);
            Label sub = new Label(); sub.Text = "由设备扫描附近 2.4GHz 网络 · 密码只经 USB 写入设备，不在电脑保存或显示"; sub.AutoSize = true; sub.ForeColor = Color.FromArgb(184, 201, 224); sub.Font = F(8.5F); sub.Location = new Point(24, 40); header.Controls.Add(sub);
            connLabel = new Label(); connLabel.AutoSize = false; connLabel.Size = new Size(190, 26); connLabel.TextAlign = ContentAlignment.MiddleRight; connLabel.Anchor = AnchorStyles.Top | AnchorStyles.Right; connLabel.Location = new Point(508, 19); connLabel.Font = F(8.5F, FontStyle.Bold); connLabel.Text = "● 未连接"; connLabel.ForeColor = Color.FromArgb(255, 190, 190); header.Controls.Add(connLabel);

            Panel body = new Panel(); body.Dock = DockStyle.Fill; body.BackColor = Palette.Bg; Controls.Add(body); body.BringToFront();

            CardPanel currentCard = new CardPanel(); currentCard.Location = new Point(18, 14); currentCard.Size = new Size(684, 90); currentCard.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right; body.Controls.Add(currentCard);
            AddLabel(currentCard, "当前设备 WiFi", 16, 11, 8.5F, Palette.Muted);
            currentSsidLabel = AddLabel(currentCard, "尚未配置", 16, 31, 11F, Palette.Ink); currentSsidLabel.Font = F(11F, FontStyle.Bold); currentSsidLabel.AutoSize = false; currentSsidLabel.Size = new Size(390, 24); currentSsidLabel.AutoEllipsis = true;
            stateLabel = AddLabel(currentCard, "请选择网络并连接", 16, 59, 9F, Palette.Muted); stateLabel.AutoSize = false; stateLabel.Size = new Size(410, 22); stateLabel.AutoEllipsis = true;
            ipLabel = AddLabel(currentCard, "", 426, 59, 8.3F, Palette.Muted); ipLabel.AutoSize = false; ipLabel.Size = new Size(240, 24); ipLabel.TextAlign = ContentAlignment.MiddleRight; ipLabel.Anchor = AnchorStyles.Top | AnchorStyles.Right;

            Label scanTitle = AddLabel(body, "附近的 2.4GHz 网络", 20, 114, 10F, Palette.Ink); scanTitle.Font = F(10F, FontStyle.Bold);
            scanInfo = AddLabel(body, "点击右侧按钮扫描", 194, 117, 8.3F, Palette.Muted); scanInfo.AutoSize = false; scanInfo.Size = new Size(350, 20); scanInfo.AutoEllipsis = true;
            scanBtn = PlainButton.Make("扫描附近网络", Palette.Blue, Color.White, 112, 30); scanBtn.Location = new Point(590, 108); scanBtn.Anchor = AnchorStyles.Top | AnchorStyles.Right; scanBtn.Click += async delegate { await StartScanAsync(); }; body.Controls.Add(scanBtn);

            networkList = new ListView(); networkList.View = View.Details; networkList.FullRowSelect = true; networkList.MultiSelect = false; networkList.HideSelection = false; networkList.GridLines = true; networkList.BorderStyle = BorderStyle.FixedSingle; networkList.Font = F(9F); networkList.Location = new Point(18, 144); networkList.Size = new Size(684, 190); networkList.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            networkList.Columns.Add("网络名称（SSID）", 330, HorizontalAlignment.Left); networkList.Columns.Add("信号", 110, HorizontalAlignment.Left); networkList.Columns.Add("信道", 55, HorizontalAlignment.Left); networkList.Columns.Add("安全", 100, HorizontalAlignment.Left);
            networkList.SelectedIndexChanged += delegate { if (!suppressSelection && networkList.SelectedItems.Count > 0) SelectNetwork((WifiScanItem)networkList.SelectedItems[0].Tag); };
            networkList.DoubleClick += delegate { passBox.Focus(); };
            networkList.Click += delegate { if (networkList.SelectedItems.Count > 0) SelectNetwork((WifiScanItem)networkList.SelectedItems[0].Tag); };
            body.Controls.Add(networkList);

            CardPanel setup = new CardPanel(); setup.Location = new Point(18, 346); setup.Size = new Size(684, 270); setup.Anchor = AnchorStyles.Top | AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right; body.Controls.Add(setup);
            Label st = AddLabel(setup, "连接到一个网络", 18, 13, 10F, Palette.Ink); st.Font = F(10F, FontStyle.Bold);

            AddLabel(setup, "SSID", 18, 56, 9F, Palette.Ink);
            ssidBox = new TextBox(); ssidBox.Font = F(10F); ssidBox.Location = new Point(94, 52); ssidBox.Width = 562; ssidBox.MaxLength = 100; setup.Controls.Add(ssidBox);

            AddLabel(setup, "密码", 18, 96, 9F, Palette.Ink);
            passBox = new TextBox(); passBox.Font = F(10F); passBox.Location = new Point(94, 92); passBox.Width = 398; passBox.MaxLength = 80; passBox.UseSystemPasswordChar = true; setup.Controls.Add(passBox);
            showPassCheck = new CheckBox(); showPassCheck.Text = "显示密码"; showPassCheck.AutoSize = true; showPassCheck.Font = F(8.5F); showPassCheck.Location = new Point(502, 97); showPassCheck.CheckedChanged += delegate { passBox.UseSystemPasswordChar = !showPassCheck.Checked; }; setup.Controls.Add(showPassCheck);
            pastePassBtn = PlainButton.Make("粘贴", Palette.Soft, Palette.Ink, 62, 28); pastePassBtn.Location = new Point(594, 92); pastePassBtn.Click += delegate { PastePassword(); }; setup.Controls.Add(pastePassBtn);

            Label info = AddLabel(setup, "从列表选择网络，或手动输入隐藏 SSID。加密网络密码 8–63 个字符或 64 位十六进制；密码留空表示开放网络。\r\n密码只通过 USB 交给设备，不写入电脑设置、日志或注册表；保存后密码框会立即清空。", 18, 130, 8.2F, Palette.Muted); info.AutoSize = false; info.Size = new Size(648, 40);

            connectBtn = PlainButton.Make("保存并连接", Palette.Green, Color.White, 176, 38); connectBtn.Font = F(9.5F, FontStyle.Bold); connectBtn.Location = new Point(18, 186); connectBtn.Click += async delegate { await ConnectAsync(); }; setup.Controls.Add(connectBtn);
            closeBtn = PlainButton.Make("关闭", Palette.Soft, Palette.Ink, 86, 38); closeBtn.Location = new Point(204, 186); closeBtn.Click += delegate { Close(); }; setup.Controls.Add(closeBtn);
            messageLabel = AddLabel(setup, "准备就绪。设备仅在用网时开启 WiFi；上次连接成功即表示凭据可用。", 18, 234, 8.5F, Palette.Muted); messageLabel.AutoSize = false; messageLabel.Size = new Size(648, 28); messageLabel.Anchor = AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right; messageLabel.AutoEllipsis = true;
        }

        private void SetBusy(bool on)
        {
            busy = on;
            scanBtn.Enabled = !on && client.IsConnected;
            connectBtn.Enabled = !on && client.IsConnected;
            networkList.Enabled = !on;
            ssidBox.Enabled = !on;
            passBox.Enabled = !on;
            showPassCheck.Enabled = !on;
            pastePassBtn.Enabled = !on;
        }

        private void UpdateConnLabel()
        {
            bool c = client.IsConnected;
            connLabel.Text = c ? "● 已连接（串口）" : "● 未连接";
            connLabel.ForeColor = c ? Palette.GreenLight : Color.FromArgb(255, 190, 190);
            if (!busy) { scanBtn.Enabled = c; connectBtn.Enabled = c; }
        }

        private void ShowMessage(string text, Color color)
        {
            messageLabel.ForeColor = color;
            messageLabel.Text = text;
        }

        private void SelectNetwork(WifiScanItem item)
        {
            if (item == null) return;
            ssidBox.Text = item.Ssid;
            passBox.Focus();
            if (!item.Secure) ShowMessage("所选网络为开放网络，密码留空即可连接。", Palette.Blue);
            else ShowMessage("已选择“" + item.Ssid + "”。请输入 WiFi 密码后点击“保存并连接”。", Palette.Muted);
        }

        private void PastePassword()
        {
            try
            {
                if (!Clipboard.ContainsText()) { ShowMessage("剪贴板没有文本。", Palette.Red); return; }
                string t = Clipboard.GetText().Replace("\r", "").Replace("\n", "");
                if (t.Length > 64) { ShowMessage("剪贴板文本超过 WiFi 密码长度上限。", Palette.Red); return; }
                passBox.Text = t; passBox.UseSystemPasswordChar = !showPassCheck.Checked;
                ShowMessage("已粘贴到隐藏密码框（未显示/未保存）。点击“保存并连接”后才会发送到设备。", Palette.Blue);
            }
            catch (Exception ex) { ShowMessage("读取剪贴板失败：" + ex.Message, Palette.Red); }
        }

        private void ApplyStatus(Dictionary<string, object> r)
        {
            configured = JsonHelper.Bool(r, "configured", false);
            string ssid = JsonHelper.Str(r, "ssid", "");
            string link = JsonHelper.Str(r, "link", "off");
            string last = JsonHelper.Str(r, "lastResult", "none");
            int rssi = JsonHelper.Int(r, "rssi", 0);
            string ip = JsonHelper.Str(r, "ip", "");
            lastScanVersion = JsonHelper.Int(r, "scanVersion", lastScanVersion);
            lastScanning = JsonHelper.Bool(r, "scanning", false);
            bool scanOk = JsonHelper.Bool(r, "scanOk", true);
            if (configured) { lastSsid = ssid; currentSsidLabel.Text = ssid; }
            else currentSsidLabel.Text = "尚未配置 WiFi";
            if (last == "connecting" || link == "connecting") { stateLabel.Text = "正在连接所选网络…"; stateLabel.ForeColor = Palette.Blue; }
            else if (last == "succeeded") { stateLabel.Text = link == "connected" ? "● 已连接并在线" : "● 上次连接成功（设备 WiFi 按需开启）"; stateLabel.ForeColor = Palette.Green; }
            else if (last == "failed") { stateLabel.Text = "● 上次连接失败：SSID 不可达或密码错误"; stateLabel.ForeColor = Palette.Red; }
            else { stateLabel.Text = configured ? "● 凭据已保存，尚未测试连接" : "请选择网络并连接"; stateLabel.ForeColor = Palette.Muted; }
            ipLabel.Text = configured ? ("上次 IP " + (ip.Length > 0 ? ip : "--") + (rssi != 0 ? " · " + rssi.ToString(CultureInfo.InvariantCulture) + " dBm" : "")) : "";

            List<WifiScanItem> items = new List<WifiScanItem>();
            foreach (object o in JsonHelper.Array(r, "scanResults"))
            {
                Dictionary<string, object> d = JsonHelper.Dict(o); if (d == null) continue;
                WifiScanItem it = new WifiScanItem(); it.Ssid = JsonHelper.Str(d, "ssid"); it.Rssi = JsonHelper.Int(d, "rssi", 0); it.Channel = JsonHelper.Int(d, "channel", 0); it.Secure = JsonHelper.Bool(d, "secure", true); items.Add(it);
            }
            string sig = "";
            foreach (WifiScanItem it in items) sig += it.Ssid + "|" + it.Rssi + "|" + it.Channel + "|" + it.Secure + "\n";
            if (sig != scanSignature)
            {
                scanSignature = sig; lastItems = items;
                string wanted = ssidBox.Text;
                suppressSelection = true;
                networkList.BeginUpdate(); networkList.Items.Clear();
                foreach (WifiScanItem it in items)
                {
                    ListViewItem row = new ListViewItem(it.Ssid); row.SubItems.Add(it.Rssi.ToString(CultureInfo.InvariantCulture) + " dBm"); row.SubItems.Add(it.Channel.ToString(CultureInfo.InvariantCulture)); row.SubItems.Add(it.Secure ? "加密" : "开放"); row.Tag = it; networkList.Items.Add(row);
                    if (wanted.Length > 0 && it.Ssid == wanted) row.Selected = true;
                }
                networkList.EndUpdate(); suppressSelection = false;
                if (wanted.Length == 0 && items.Count > 0)
                {
                    suppressSelection = true; networkList.Items[0].Selected = true; suppressSelection = false;
                    ssidBox.Text = items[0].Ssid;
                }
            }
            if (!busy)
            {
                if (!scanOk) scanInfo.Text = "扫描失败，请重试";
                else if (lastScanning) scanInfo.Text = "正在扫描附近 2.4GHz WiFi…";
                else scanInfo.Text = items.Count == 0 ? "未发现 2.4GHz 网络" : "发现 " + items.Count + " 个网络（已去重 · 按信号排序）";
            }
        }

        private async Task<bool> FetchStatusAsync(bool showError)
        {
            if (!client.IsConnected) { UpdateConnLabel(); return false; }
            Dictionary<string, object> r = null; Exception failure = null;
            try { r = await client.RequestAsync("wifi.status", null, 3000); }
            catch (Exception ex) { failure = ex; }
            if (r != null) { ApplyStatus(r); return true; }
            if (showError) ShowMessage("读取 WiFi 状态失败：" + FriendlyError(failure), Palette.Red);
            return false;
        }

        private async Task OnShownAsync()
        {
            UpdateConnLabel();
            if (!client.IsConnected) { ShowMessage("设备未连接。请先在主窗口连接串口。", Palette.Red); SetBusy(false); return; }
            await FetchStatusAsync(false);
            await StartScanAsync();
        }

        private async Task TimerTickAsync()
        {
            if (busy || statusRefreshing || !client.IsConnected) { UpdateConnLabel(); return; }
            statusRefreshing = true;
            await FetchStatusAsync(false);
            statusRefreshing = false;
            UpdateConnLabel();
        }

        private async Task StartScanAsync()
        {
            if (busy || !client.IsConnected) { UpdateConnLabel(); return; }
            SetBusy(true); scanInfo.ForeColor = Palette.Blue; scanInfo.Text = "正在扫描附近 2.4GHz WiFi…"; ShowMessage("设备正在扫描，约需几秒…", Palette.Blue);
            Exception failure = null; int baseline = lastScanVersion; bool completed = false;
            try
            {
                Dictionary<string, object> r = await client.RequestAsync("wifi.scan", null, 3500);
                baseline = JsonHelper.Int(r, "scanVersion", baseline);
                for (int i = 0; i < 40; ++i)
                {
                    await Task.Delay(450);
                    if (!await FetchStatusAsync(false)) break;
                    if (!lastScanning && lastScanVersion != baseline) { completed = true; break; }
                }
            }
            catch (Exception ex) { failure = ex; }
            SetBusy(false);
            if (failure != null) { scanInfo.ForeColor = Palette.Red; scanInfo.Text = "扫描失败"; ShowMessage("WiFi 扫描失败：" + FriendlyError(failure), Palette.Red); }
            else if (!completed) { scanInfo.ForeColor = Palette.Red; scanInfo.Text = "扫描超时"; ShowMessage("等待设备扫描超时，请重试。", Palette.Red); }
            else { scanInfo.ForeColor = Palette.Muted; ShowMessage(lastItems.Count == 0 ? "未发现网络；可手动输入 SSID。" : "扫描完成，请选择网络并输入密码。", Palette.Muted); scanInfo.Text = lastScanning ? "正在扫描附近 2.4GHz WiFi…" : (lastItems.Count == 0 ? "未发现 2.4GHz 网络" : "发现 " + lastItems.Count + " 个网络（已去重 · 按信号排序）"); }
        }

        private string WifiValidation(string ssid, string pass, WifiScanItem selected)
        {
            if (ssid.Length == 0) return "请输入或选择一个 WiFi 网络名称（SSID）。";
            if (Encoding.UTF8.GetByteCount(ssid) > 32) return "SSID 太长：WiFi SSID 最多 32 个 UTF-8 字节。";
            foreach (char ch in ssid) if (ch < 0x20 || ch == 0x7f) return "SSID 不能包含换行或控制字符。";
            if (pass.Length > 0)
            {
                if (pass.Length < 8 || pass.Length > 64) return "加密网络密码需为 8–63 个字符，或 64 位十六进制。";
                foreach (char ch in pass) if (ch < 0x20 || ch > 0x7e) return "WiFi 密码只能包含可见 ASCII 字符（当前固件不支持中文/非ASCII密码）。";
                if (pass.Length == 64)
                {
                    foreach (char ch in pass) if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) return "64 个字符的密码必须是十六进制（0–9、a–f、A–F）。";
                }
            }
            else if (selected != null && selected.Secure && string.Equals(selected.Ssid, ssid, StringComparison.Ordinal)) return "所选网络为加密网络，请输入 WiFi 密码。";
            return null;
        }

        private string FriendlyError(Exception ex)
        {
            ProtocolException pe = ex as ProtocolException;
            if (pe != null)
            {
                switch (pe.Code)
                {
                    case "bad_ssid": return "SSID 不合法（需 1–32 字节，不能含控制字符）。";
                    case "bad_password": return "密码格式不合法（8–63 个可见 ASCII 字符，或 64 位十六进制；留空表示开放网络）。";
                    case "bad_wifi": return "配网请求缺少 SSID 或密码字段。";
                    case "scan_busy": return "设备正在扫描或忙，请稍后再试。";
                    case "net_unavailable": return "设备网络服务不可用。";
                    case "save_failed": return "设备无法保存 WiFi 配置（NVS 写入失败）。";
                    default: return "设备返回错误：" + pe.Code;
                }
            }
            if (ex is TimeoutException) return "设备响应超时。";
            if (ex is IOException) return ex.Message;
            return ex.Message;
        }

        private async Task ConnectAsync()
        {
            if (busy || !client.IsConnected) { UpdateConnLabel(); return; }
            string ssid = ssidBox.Text;
            string pass = passBox.Text;
            WifiScanItem selected = networkList.SelectedItems.Count > 0 ? (WifiScanItem)networkList.SelectedItems[0].Tag : null;
            string problem = WifiValidation(ssid, pass, selected);
            if (problem != null) { ShowMessage(problem, Palette.Red); passBox.Focus(); return; }
            if (configured && MessageBox.Show(this, "将更换设备 WiFi 为“" + ssid + "”，原 WiFi 配置会被覆盖。\r\n\r\n继续写入设备并连接吗？", "确认更换 WiFi", MessageBoxButtons.YesNo, MessageBoxIcon.Question) != DialogResult.Yes) return;
            SetBusy(true); ShowMessage("正在通过 USB 写入 WiFi 配置…", Palette.Blue);
            Exception failure = null; bool saved = false;
            try
            {
                Dictionary<string, object> a = new Dictionary<string, object>(); a["ssid"] = ssid; a["password"] = pass;
                await client.RequestAsync("wifi.set", a, 5500);
                saved = true;
            }
            catch (Exception ex) { failure = ex; }
            passBox.Text = ""; showPassCheck.Checked = false; pass = "";
            if (!saved) { SetBusy(false); ShowMessage("保存 WiFi 失败：" + FriendlyError(failure), Palette.Red); return; }
            ShowMessage("已保存到设备，正在连接“" + ssid + "”…", Palette.Blue);
            string finalState = "timeout"; Exception statusFailure = null;
            try
            {
                for (int i = 0; i < 55; ++i)
                {
                    await Task.Delay(650);
                    if (!await FetchStatusAsync(false)) { statusFailure = new IOException("与设备的连接已中断"); break; }
                    if (configured && string.Equals(lastSsid, ssid, StringComparison.Ordinal))
                    {
                        if (stateLabel.Text.Contains("上次连接成功") || stateLabel.Text.Contains("已连接并在线")) { finalState = "ok"; break; }
                        if (stateLabel.Text.Contains("上次连接失败")) { finalState = "failed"; break; }
                    }
                }
            }
            catch (Exception ex) { statusFailure = ex; }
            SetBusy(false);
            if (finalState == "ok") ShowMessage("连接成功：设备已能使用 WiFi“" + ssid + "”。设备会按需休眠射频；凭据已保存到 NVS。", Palette.Green);
            else if (finalState == "failed") ShowMessage("设备连接失败：SSID 不可达、或密码错误。原配置已被新配置覆盖；请确认 2.4GHz WiFi 名称/密码及信号后重试。", Palette.Red);
            else if (statusFailure != null) ShowMessage("等待连接结果失败：" + FriendlyError(statusFailure), Palette.Red);
            else ShowMessage("等待设备连接超时：请检查 2.4GHz WiFi 信号/密码。设备可能仍在重试；可稍后点“扫描附近网络”再查看状态。", Palette.Red);
        }
    }
}

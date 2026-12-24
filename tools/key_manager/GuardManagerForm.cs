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
    internal class GuardProfileView
    {
        public int Id;
        public string Provider = "";
        public string Label = "";
        public bool BoundNow;
        public bool Enabled;
        public bool LowEnabled;
        public long LowMicros;
        public string Currency = "";
        public int RunwayDays;
        public bool HasBalance;
        public bool Numeric;
        public long BalanceMicros;
        public string BalanceCurrency = "";
        public uint FetchedAt;
        public List<string> Reasons = new List<string>();
        public bool Acked;
        public uint LastAlertAt;
        public bool TrendValid;
        public string TrendReason = "";
        public bool TrendInfinite;
        public long DailyBurnMicros;
        public long DaysLeftMilli;
        public uint CoveredSeconds;
        public uint SpanSeconds;
        public int SampleCount;
        public string TrendCurrency = "";
    }

    internal class GuardManagerForm : Form
    {
        private readonly AqmClient client;
        private readonly System.Windows.Forms.Timer statusTimer = new System.Windows.Forms.Timer();
        private readonly List<GuardProfileView> profiles = new List<GuardProfileView>();
        private Label connLabel;
        private Label audioStatusLabel;
        private CheckBox autoSoundCheck;
        private NumericUpDown volumeUpDown;
        private ComboBox repeatCombo;
        private CheckBox quietCheck;
        private TextBox quietStartBox;
        private TextBox quietEndBox;
        private ComboBox testPatternCombo;
        private Button testBtn;
        private Button saveSettingsBtn;
        private Label messageLabel;
        private ListView profileList;
        private Label editorTitle;
        private Label editorHint;
        private CheckBox ruleEnabledCheck;
        private Label balanceInfoLabel;
        private CheckBox lowEnabledCheck;
        private TextBox lowAmountBox;
        private Label lowCurrencyLabel;
        private CheckBox runwayEnabledCheck;
        private NumericUpDown runwayDaysUpDown;
        private Label guardDetailLabel;
        private Button saveRuleBtn;
        private Button ackBtn;
        private Button refreshBtn;
        private Button closeBtn;
        private bool busy;
        private bool statusRefreshing;
        private bool populating;
        private bool globalDirty;
        private bool editorDirty;
        private int selectedId;
        private bool loaded;
        private bool audioOk;

        public GuardManagerForm(AqmClient sharedClient)
        {
            client = sharedClient;
            BuildUi();
            Shown += async delegate { await OnShownAsync(); };
            FormClosing += delegate { statusTimer.Stop(); };
            statusTimer.Interval = 3000;
            statusTimer.Tick += async delegate { if (!busy && !statusRefreshing) await RefreshStatusAsync(false); };
            statusTimer.Start();
        }

        private Font F(float size, FontStyle style = FontStyle.Regular) { return new Font("Microsoft YaHei UI", size, style); }

        private Label AddLabel(Control parent, string text, int x, int y, float size = 9F, Color? color = null)
        {
            Label l = new Label(); l.Text = text; l.AutoSize = true; l.Location = new Point(x, y); l.Font = F(size); l.ForeColor = color ?? Palette.Ink; parent.Controls.Add(l); return l;
        }

        private void BuildUi()
        {
            Text = "AIQuotaMeter 余额守护";
            ClientSize = new Size(900, 820);
            FormBorderStyle = FormBorderStyle.FixedDialog;
            MaximizeBox = false; MinimizeBox = false;
            StartPosition = FormStartPosition.CenterParent;
            BackColor = Palette.Bg; Font = F(9F); ForeColor = Palette.Ink;

            Panel header = new Panel(); header.Dock = DockStyle.Top; header.Height = 64; header.BackColor = Palette.Navy; Controls.Add(header);
            Label title = new Label(); title.Text = "余额守护"; title.AutoSize = true; title.ForeColor = Color.White; title.Font = F(15F, FontStyle.Bold); title.Location = new Point(22, 10); header.Controls.Add(title);
            Label sub = new Label(); sub.Text = "屏幕告警 + 可选本地提示音 · 阈值、提醒和趋势状态由设备判断，配置只保存到设备"; sub.AutoSize = true; sub.ForeColor = Color.FromArgb(184, 201, 224); sub.Font = F(8.5F); sub.Location = new Point(24, 40); header.Controls.Add(sub);
            connLabel = new Label(); connLabel.AutoSize = false; connLabel.Size = new Size(190, 26); connLabel.TextAlign = ContentAlignment.MiddleRight; connLabel.Anchor = AnchorStyles.Top | AnchorStyles.Right; connLabel.Location = new Point(688, 19); connLabel.Font = F(8.5F, FontStyle.Bold); connLabel.Text = "● 未连接"; connLabel.ForeColor = Color.FromArgb(255, 190, 190); header.Controls.Add(connLabel);

            Panel body = new Panel(); body.Dock = DockStyle.Fill; body.BackColor = Palette.Bg; Controls.Add(body); body.BringToFront();

            CardPanel global = new CardPanel(); global.Location = new Point(18, 12); global.Size = new Size(864, 190); body.Controls.Add(global);
            Label gt = AddLabel(global, "提醒设置（全局）", 18, 12, 10F, Palette.Ink); gt.Font = F(10F, FontStyle.Bold);
            autoSoundCheck = new CheckBox(); autoSoundCheck.Text = "自动发声（关闭时屏幕告警仍显示）"; autoSoundCheck.AutoSize = true; autoSoundCheck.Font = F(9F); autoSoundCheck.Location = new Point(18, 43); global.Controls.Add(autoSoundCheck);
            audioStatusLabel = AddLabel(global, "正在读取设备音频状态…", 310, 45, 8.3F, Palette.Muted); audioStatusLabel.AutoSize = false; audioStatusLabel.Size = new Size(530, 22); audioStatusLabel.AutoEllipsis = true;
            AddLabel(global, "音量", 18, 83, 9F, Palette.Ink);
            volumeUpDown = new NumericUpDown(); volumeUpDown.Minimum = 0; volumeUpDown.Maximum = 100; volumeUpDown.Value = 50; volumeUpDown.Font = F(9F); volumeUpDown.Location = new Point(70, 79); volumeUpDown.Width = 62; global.Controls.Add(volumeUpDown);
            AddLabel(global, "重复提醒", 166, 83, 9F, Palette.Ink);
            repeatCombo = new ComboBox(); repeatCombo.DropDownStyle = ComboBoxStyle.DropDownList; repeatCombo.Font = F(9F); repeatCombo.Location = new Point(246, 79); repeatCombo.Width = 112; repeatCombo.Items.Add(new RepeatItem(0, "不重复")); repeatCombo.Items.Add(new RepeatItem(30, "30 分钟")); repeatCombo.Items.Add(new RepeatItem(60, "1 小时")); repeatCombo.Items.Add(new RepeatItem(180, "3 小时")); repeatCombo.SelectedIndex = 2; global.Controls.Add(repeatCombo);
            quietCheck = new CheckBox(); quietCheck.Text = "静音时段"; quietCheck.AutoSize = true; quietCheck.Font = F(9F); quietCheck.Location = new Point(388, 81); global.Controls.Add(quietCheck);
            AddLabel(global, "从", 480, 83, 8.5F, Palette.Muted);
            quietStartBox = new TextBox(); quietStartBox.Font = F(9F); quietStartBox.Location = new Point(505, 79); quietStartBox.Width = 54; quietStartBox.MaxLength = 5; quietStartBox.Text = "22:00"; global.Controls.Add(quietStartBox);
            AddLabel(global, "至", 568, 83, 8.5F, Palette.Muted);
            quietEndBox = new TextBox(); quietEndBox.Font = F(9F); quietEndBox.Location = new Point(593, 79); quietEndBox.Width = 54; quietEndBox.MaxLength = 5; quietEndBox.Text = "08:00"; global.Controls.Add(quietEndBox);
            Label quietHint = AddLabel(global, "跨午夜；起止相同=不静音", 660, 83, 8F, Palette.Muted);

            AddLabel(global, "试听", 18, 123, 9F, Palette.Ink);
            testPatternCombo = new ComboBox(); testPatternCombo.DropDownStyle = ComboBoxStyle.DropDownList; testPatternCombo.Font = F(9F); testPatternCombo.Location = new Point(60, 119); testPatternCombo.Width = 156; testPatternCombo.Items.Add(new PatternItem("low", "低余额提示音")); testPatternCombo.Items.Add(new PatternItem("runway", "可用不足提示音")); testPatternCombo.Items.Add(new PatternItem("auth", "鉴权/账号异常")); testPatternCombo.Items.Add(new PatternItem("stale", "数据过期提示音")); testPatternCombo.SelectedIndex = 0; global.Controls.Add(testPatternCombo);
            testBtn = PlainButton.Make("试听", Palette.Soft, Palette.Ink, 86, 30); testBtn.Location = new Point(226, 115); testBtn.Click += async delegate { await TestSoundAsync(); }; global.Controls.Add(testBtn);
            saveSettingsBtn = PlainButton.Make("保存提醒设置", Palette.Blue, Color.White, 126, 32); saveSettingsBtn.Font = F(9F, FontStyle.Bold); saveSettingsBtn.Location = new Point(720, 114); saveSettingsBtn.Click += async delegate { await SaveSettingsAsync(); }; global.Controls.Add(saveSettingsBtn);
            messageLabel = AddLabel(global, "提醒默认关闭；先设置阈值/提醒，再点击保存。", 18, 157, 8.4F, Palette.Muted); messageLabel.AutoSize = false; messageLabel.Size = new Size(828, 24); messageLabel.AutoEllipsis = true;

            Label listTitle = AddLabel(body, "账号规则与实时状态", 20, 214, 10F, Palette.Ink); listTitle.Font = F(10F, FontStyle.Bold);
            Label listSub = AddLabel(body, "告警只监控已绑定卡片的账号；同一账号绑定两张卡也只算一个告警。选择账号后在下方编辑并保存规则。", 216, 217, 8.3F, Palette.Muted);

            profileList = new ListView(); profileList.View = View.Details; profileList.FullRowSelect = true; profileList.MultiSelect = false; profileList.HideSelection = false; profileList.GridLines = true; profileList.BorderStyle = BorderStyle.FixedSingle; profileList.Font = F(8.8F); profileList.Location = new Point(18, 262); profileList.Size = new Size(864, 240); body.Controls.Add(profileList);
            profileList.Columns.Add("账号", 150); profileList.Columns.Add("类型", 76); profileList.Columns.Add("绑定", 68); profileList.Columns.Add("告警", 64); profileList.Columns.Add("最近余额", 138); profileList.Columns.Add("实时状态", 200); profileList.Columns.Add("趋势估算", 130);
            profileList.SelectedIndexChanged += delegate { if (!populating && profileList.SelectedItems.Count > 0) SelectProfile((GuardProfileView)profileList.SelectedItems[0].Tag); };

            CardPanel editor = new CardPanel(); editor.Location = new Point(18, 514); editor.Size = new Size(864, 196); body.Controls.Add(editor);
            editorTitle = AddLabel(editor, "选择账号", 18, 11, 10.5F, Palette.Ink); editorTitle.Font = F(10.5F, FontStyle.Bold);
            editorHint = AddLabel(editor, "", 300, 14, 8.2F, Palette.Muted); editorHint.AutoSize = false; editorHint.Size = new Size(546, 20); editorHint.TextAlign = ContentAlignment.MiddleRight; editorHint.AutoEllipsis = true;
            ruleEnabledCheck = new CheckBox(); ruleEnabledCheck.Text = "启用此账号的告警（含鉴权/不可用/数据过期）"; ruleEnabledCheck.AutoSize = true; ruleEnabledCheck.Font = F(9F); ruleEnabledCheck.Location = new Point(18, 44); editor.Controls.Add(ruleEnabledCheck);
            balanceInfoLabel = AddLabel(editor, "", 390, 46, 8.3F, Palette.Muted); balanceInfoLabel.AutoSize = false; balanceInfoLabel.Size = new Size(456, 22); balanceInfoLabel.TextAlign = ContentAlignment.MiddleRight; balanceInfoLabel.AutoEllipsis = true;
            lowEnabledCheck = new CheckBox(); lowEnabledCheck.Text = "低余额阈值"; lowEnabledCheck.AutoSize = true; lowEnabledCheck.Font = F(9F); lowEnabledCheck.Location = new Point(18, 80); editor.Controls.Add(lowEnabledCheck);
            lowAmountBox = new TextBox(); lowAmountBox.Font = F(9.5F); lowAmountBox.Location = new Point(142, 76); lowAmountBox.Width = 138; editor.Controls.Add(lowAmountBox);
            lowCurrencyLabel = AddLabel(editor, "", 290, 80, 9F, Palette.Muted);
            Label lowHint = AddLabel(editor, "仅在最新余额为可用数值时比较；币种来自设备最近成功余额", 420, 81, 8F, Palette.Muted);
            runwayEnabledCheck = new CheckBox(); runwayEnabledCheck.Text = "预计可用不足"; runwayEnabledCheck.AutoSize = true; runwayEnabledCheck.Font = F(9F); runwayEnabledCheck.Location = new Point(18, 114); editor.Controls.Add(runwayEnabledCheck);
            runwayDaysUpDown = new NumericUpDown(); runwayDaysUpDown.Minimum = 1; runwayDaysUpDown.Maximum = 99; runwayDaysUpDown.Value = 3; runwayDaysUpDown.Font = F(9F); runwayDaysUpDown.Location = new Point(154, 110); runwayDaysUpDown.Width = 58; editor.Controls.Add(runwayDaysUpDown);
            Label runwayHint = AddLabel(editor, "天（低于此值提醒；需至少 6 小时有效趋势，估算仅供参考）", 222, 115, 8.1F, Palette.Muted);
            guardDetailLabel = AddLabel(editor, "", 18, 138, 8.2F, Palette.Muted); guardDetailLabel.AutoSize = false; guardDetailLabel.Size = new Size(828, 20); guardDetailLabel.AutoEllipsis = true;
            saveRuleBtn = PlainButton.Make("保存账号规则", Palette.Green, Color.White, 150, 34); saveRuleBtn.Font = F(9.5F, FontStyle.Bold); saveRuleBtn.Location = new Point(18, 158); saveRuleBtn.Click += async delegate { await SaveRuleAsync(); }; editor.Controls.Add(saveRuleBtn);
            ackBtn = PlainButton.Make("全部确认", Palette.Soft, Palette.Ink, 98, 34); ackBtn.Location = new Point(178, 158); ackBtn.Click += async delegate { await AckAllAsync(); }; editor.Controls.Add(ackBtn);
            refreshBtn = PlainButton.Make("刷新状态", Palette.Soft, Palette.Ink, 98, 34); refreshBtn.Location = new Point(286, 158); refreshBtn.Click += async delegate { await RefreshStatusAsync(true); }; editor.Controls.Add(refreshBtn);
            closeBtn = PlainButton.Make("关闭", Palette.Soft, Palette.Ink, 82, 34); closeBtn.Location = new Point(764, 158); closeBtn.Click += delegate { Close(); }; editor.Controls.Add(closeBtn);

            EventHandler markGlobal = delegate { if (!populating) globalDirty = true; };
            autoSoundCheck.CheckedChanged += markGlobal; volumeUpDown.ValueChanged += markGlobal; repeatCombo.SelectedIndexChanged += markGlobal; quietCheck.CheckedChanged += markGlobal; quietStartBox.TextChanged += markGlobal; quietEndBox.TextChanged += markGlobal;
            EventHandler markEditor = delegate { if (!populating) editorDirty = true; };
            ruleEnabledCheck.CheckedChanged += markEditor; lowEnabledCheck.CheckedChanged += markEditor; lowAmountBox.TextChanged += markEditor; runwayEnabledCheck.CheckedChanged += markEditor; runwayDaysUpDown.ValueChanged += markEditor;
            lowEnabledCheck.CheckedChanged += delegate { if (!populating) UpdateEditorEnabledState(); };
            UpdateEditorEnabledState();
            UpdateConnectionUi();
        }

        private void UpdateConnectionUi()
        {
            bool c = client.IsConnected;
            connLabel.Text = c ? "● 已连接（串口）" : "● 未连接";
            connLabel.ForeColor = c ? Palette.GreenLight : Color.FromArgb(255, 190, 190);
            bool can = c && !busy;
            autoSoundCheck.Enabled = can; volumeUpDown.Enabled = can; repeatCombo.Enabled = can; quietCheck.Enabled = can; quietStartBox.Enabled = can; quietEndBox.Enabled = can; saveSettingsBtn.Enabled = can;
            testBtn.Enabled = can && audioOk; testPatternCombo.Enabled = can;
            profileList.Enabled = can; saveRuleBtn.Enabled = can && selectedId > 0; ackBtn.Enabled = can; refreshBtn.Enabled = can;
            if (!c) audioStatusLabel.Text = "请先在主窗口连接设备。";
            else if (!loaded) audioStatusLabel.Text = "正在读取设备音频状态…";
            else audioStatusLabel.ForeColor = audioOk ? Palette.Green : Palette.Red;
        }

        private void SetBusy(bool on)
        {
            busy = on;
            UseWaitCursor = on;
            UpdateConnectionUi();
        }

        private void ShowMessage(string text, Color color)
        {
            messageLabel.ForeColor = color;
            messageLabel.Text = text;
        }

        private static string ErrorText(Exception ex)
        {
            ProtocolException pe = ex as ProtocolException;
            if (pe != null)
            {
                switch (pe.Code)
                {
                    case "unknown_op": return "设备固件不支持余额守护，请升级到 v0.9.0 或更高版本。";
                    case "guard_unavailable": return "设备尚未就绪余额守护。";
                    case "invalid_arg": return "参数无效，请检查音量、静音时段（HH:MM）、阈值或天数。";
                    case "currency_unknown": return "设备尚无该账号的数值余额/币种，请先成功刷新一次余额再设置阈值。";
                    case "currency_mismatch": return "规则币种与最近成功余额币种不一致，请刷新后重新设置。";
                    case "profile_not_found": return "账号已不存在，请刷新账号列表。";
                    case "save_failed": return "设备 NVS 保存失败，规则/设置未确认生效。";
                    case "audio_unavailable": return "设备音频不可用，无法播放试听音；屏幕告警仍可用。";
                    case "bad_json": return "设备无法解析请求，请重试。";
                    default: return "设备返回错误：" + pe.Code;
                }
            }
            if (ex is TimeoutException) return "设备响应超时。请关闭其他串口工具后重试。";
            if (ex is IOException) return "串口连接异常：" + ex.Message;
            return "操作失败：" + ex.Message;
        }

        private async Task OnShownAsync()
        {
            if (!client.IsConnected) { UpdateConnectionUi(); ShowMessage("请先在主窗口连接设备，再打开余额守护。", Palette.Red); return; }
            await RefreshStatusAsync(true);
        }

        private static int ParseHHMM(string text, out bool ok)
        {
            ok = false;
            if (string.IsNullOrWhiteSpace(text)) return 0;
            string[] parts = text.Trim().Split(':');
            if (parts.Length != 2) return 0;
            int h, m;
            if (!int.TryParse(parts[0], NumberStyles.None, CultureInfo.InvariantCulture, out h) || !int.TryParse(parts[1], NumberStyles.None, CultureInfo.InvariantCulture, out m)) return 0;
            if (h < 0 || h > 23 || m < 0 || m > 59) return 0;
            ok = true; return h * 60 + m;
        }

        private static string FormatHHMM(int minutes)
        {
            minutes = ((minutes % 1440) + 1440) % 1440;
            return (minutes / 60).ToString("00", CultureInfo.InvariantCulture) + ":" + (minutes % 60).ToString("00", CultureInfo.InvariantCulture);
        }

        private static string MicrosToText(long micros)
        {
            decimal d = micros / 1000000m;
            return d.ToString("0.######", CultureInfo.InvariantCulture);
        }

        private static string FormatMoneyMicros(long micros)
        {
            decimal d = micros / 1000000m;
            string s = d.ToString("0.######", CultureInfo.InvariantCulture);
            return s;
        }

        private static string FormatDays(long milli, bool infinite)
        {
            if (infinite) return "暂无消耗";
            if (milli <= 0) return "--";
            if (milli < 1000) return "不足1天";
            if (milli < 10000) { long tenths = (milli + 50) / 100; return (tenths / 10).ToString(CultureInfo.InvariantCulture) + "." + (tenths % 10).ToString(CultureInfo.InvariantCulture); } // one decimal of a day
            if (milli < 99000) return ((milli + 500) / 1000).ToString(CultureInfo.InvariantCulture) + " 天";
            return "99+ 天";
        }

        private static string TrendText(GuardProfileView p, out string detail)
        {
            detail = "";
            if (!p.TrendValid)
            {
                string why = p.TrendReason;
                if (why == "need_more_samples") return "样本不足";
                if (why == "need_more_time") return "至少需6小时";
                if (why == "low_coverage") return "有效覆盖不足";
                if (why == "time_invalid") return "时钟无效";
                return "数据不足";
            }
            string burn = FormatMoneyMicros(p.DailyBurnMicros) + " " + p.TrendCurrency + "/天";
            if (p.TrendInfinite) { detail = "有效覆盖 " + (p.CoveredSeconds / 3600.0).ToString("0.0", CultureInfo.InvariantCulture) + " 小时 · 样本 " + p.SampleCount + " · 暂无消耗"; return "暂无消耗"; }
            string days = FormatDays(p.DaysLeftMilli, false);
            if (!days.Contains("天")) days += " 天";
            detail = "估算日耗 " + burn + " · 可用约 " + days + " · 有效覆盖 " + (p.CoveredSeconds / 3600.0).ToString("0.0", CultureInfo.InvariantCulture) + " 小时 / 跨度 " + (p.SpanSeconds / 3600.0).ToString("0.0", CultureInfo.InvariantCulture) + " 小时 · 样本 " + p.SampleCount;
            return "日耗 " + burn + " · 可用约 " + days;
        }

        private static string ReasonText(string code)
        {
            switch (code)
            {
                case "low_balance": return "余额偏低";
                case "low_runway": return "可用天数不足";
                case "auth": return "鉴权失败";
                case "unavailable": return "账号不可用";
                case "stale": return "数据过期";
                default: return code;
            }
        }

        private GuardProfileView SelectedProfile()
        {
            for (int i = 0; i < profiles.Count; ++i) if (profiles[i].Id == selectedId) return profiles[i];
            return null;
        }

        private async Task RefreshStatusAsync(bool manual)
        {
            if (statusRefreshing || busy) return;
            statusRefreshing = true;
            try
            {
                if (!client.IsConnected) { UpdateConnectionUi(); if (manual) ShowMessage("设备未连接。", Palette.Red); return; }
                Dictionary<string, object> r = await client.RequestAsync("guard.status", null, 5000);
                loaded = true;
                audioOk = JsonHelper.Bool(r, "audioOk", false);
                Dictionary<string, object> st = JsonHelper.Dict(r["settings"] as object ?? null);
                if (st == null) { object o; if (r.TryGetValue("settings", out o)) st = o as Dictionary<string, object>; }
                if (st == null) st = new Dictionary<string, object>();
                if (!globalDirty)
                {
                    populating = true;
                    try
                    {
                        autoSoundCheck.Checked = JsonHelper.Bool(st, "autoSound", false);
                        int vol = JsonHelper.Int(st, "volume", 50); if (vol < 0) vol = 0; if (vol > 100) vol = 100;
                        volumeUpDown.Value = vol;
                        int repeat = JsonHelper.Int(st, "repeatMinutes", 60);
                        for (int i = 0; i < repeatCombo.Items.Count; ++i) { RepeatItem ri = repeatCombo.Items[i] as RepeatItem; if (ri != null && ri.Minutes == repeat) repeatCombo.SelectedIndex = i; }
                        quietCheck.Checked = JsonHelper.Bool(st, "quietEnabled", true);
                        quietStartBox.Text = FormatHHMM(JsonHelper.Int(st, "quietStartMin", 1320));
                        quietEndBox.Text = FormatHHMM(JsonHelper.Int(st, "quietEndMin", 480));
                    }
                    finally { populating = false; }
                }
                bool tv = JsonHelper.Bool(r, "timeValid", false);
                audioStatusLabel.ForeColor = audioOk ? Palette.Green : Palette.Red;
                audioStatusLabel.Text = (audioOk ? "音频：可用（仅输出 ES8311 扬声器）" : "音频：不可用（屏幕告警仍工作）") + " · " + (tv ? "RTC 时间有效" : "RTC 时间无效（不判断过期/静音）");

                List<GuardProfileView> next = new List<GuardProfileView>();
                foreach (object o in JsonHelper.Array(r, "profiles"))
                {
                    Dictionary<string, object> d = JsonHelper.Dict(o); if (d == null) continue;
                    GuardProfileView p = new GuardProfileView();
                    p.Id = JsonHelper.Int(d, "id", 0); p.Provider = JsonHelper.Str(d, "provider"); p.Label = JsonHelper.Str(d, "label");
                    p.BoundNow = JsonHelper.Bool(d, "boundNow", false);
                    p.Enabled = JsonHelper.Bool(d, "enabled", false); p.LowEnabled = JsonHelper.Bool(d, "lowEnabled", false);
                    p.LowMicros = JsonHelper.Long(d, "lowMicros", 0); p.Currency = JsonHelper.Str(d, "currency"); p.RunwayDays = JsonHelper.Int(d, "runwayDays", 0);
                    p.HasBalance = JsonHelper.Bool(d, "hasBalance", false); p.Numeric = JsonHelper.Bool(d, "numeric", false);
                    p.BalanceMicros = JsonHelper.Long(d, "balanceMicros", 0); p.BalanceCurrency = JsonHelper.Str(d, "balanceCurrency"); p.FetchedAt = (uint)Math.Max(0, JsonHelper.Long(d, "fetchedAt", 0));
                    foreach (object ro in JsonHelper.Array(d, "reasons")) if (ro != null) p.Reasons.Add(ro.ToString());
                    p.Acked = JsonHelper.Bool(d, "acked", false); p.LastAlertAt = (uint)Math.Max(0, JsonHelper.Long(d, "lastAlertAt", 0));
                    Dictionary<string, object> td = null; object tvo; if (d.TryGetValue("trend", out tvo)) td = tvo as Dictionary<string, object>; if (td == null) td = new Dictionary<string, object>();
                    p.TrendValid = JsonHelper.Bool(td, "valid", false); p.TrendReason = JsonHelper.Str(td, "reasonCode"); p.TrendInfinite = JsonHelper.Bool(td, "infinite", false);
                    p.DailyBurnMicros = JsonHelper.Long(td, "dailyBurnMicros", 0); p.DaysLeftMilli = JsonHelper.Long(td, "daysLeftMilli", 0);
                    p.CoveredSeconds = (uint)Math.Max(0, JsonHelper.Long(td, "coveredSeconds", 0)); p.SpanSeconds = (uint)Math.Max(0, JsonHelper.Long(td, "spanSeconds", 0)); p.SampleCount = JsonHelper.Int(td, "sampleCount", 0); p.TrendCurrency = JsonHelper.Str(td, "currency", p.BalanceCurrency);
                    next.Add(p);
                }
                profiles.Clear(); profiles.AddRange(next);
                int wanted = selectedId;
                bool hasWanted = false; foreach (GuardProfileView p in profiles) if (p.Id == wanted) hasWanted = true;
                if (!hasWanted) { wanted = profiles.Count > 0 ? profiles[0].Id : 0; editorDirty = false; }
                PopulateList(wanted);
                bool profileChanged = selectedId != wanted;
                selectedId = wanted;
                if (wanted != 0) PopulateEditor(SelectedProfile(), profileChanged || !editorDirty); else PopulateEditor(null, true);
                if (manual) ShowMessage("状态已刷新。", Palette.Muted);
            }
            catch (Exception ex)
            {
                if (ex is ProtocolException && ((ProtocolException)ex).Code == "unknown_op") ShowMessage(ErrorText(ex), Palette.Red);
                else ShowMessage(ErrorText(ex), Palette.Red);
            }
            finally { statusRefreshing = false; UpdateConnectionUi(); }
        }

        private void PopulateList(int wantedId)
        {
            populating = true;
            try
            {
                profileList.BeginUpdate(); profileList.Items.Clear();
                foreach (GuardProfileView p in profiles)
                {
                    string alertText = p.Enabled ? "启用" : "关闭";
                    string balance = p.HasBalance ? (p.Numeric ? FormatMoneyMicros(p.BalanceMicros) + " " + p.BalanceCurrency : (p.BalanceCurrency.Length > 0 ? p.BalanceCurrency : "--")) : "尚无余额";
                    string status;
                    if (!p.Enabled) status = "告警关闭";
                    else if (!p.BoundNow) status = "未绑定（暂不监控）";
                    else if (p.Reasons.Count == 0) status = "正常";
                    else { status = "告警：" + string.Join("、", p.Reasons.Select(ReasonText).ToArray()); if (p.Acked) status += "（已确认）"; }
                    string detail; string trend = TrendText(p, out detail);
                    ListViewItem row = new ListViewItem(p.Label);
                    row.SubItems.Add(p.Provider == "deepseek" ? "DeepSeek" : (p.Provider == "xixiapi" ? "xixiapi" : p.Provider));
                    row.SubItems.Add(p.BoundNow ? "已绑定" : "未绑定"); row.SubItems.Add(alertText); row.SubItems.Add(balance); row.SubItems.Add(status); row.SubItems.Add(trend);
                    row.Tag = p; row.ToolTipText = detail; profileList.Items.Add(row);
                    if (p.Id == wantedId) { row.Selected = true; row.Focused = true; }
                }
                profileList.EndUpdate();
            }
            finally { populating = false; }
        }

        private void SelectProfile(GuardProfileView p)
        {
            if (p == null) return;
            if (p.Id != selectedId) editorDirty = false;
            selectedId = p.Id;
            PopulateEditor(p, true);
            UpdateConnectionUi();
        }

        private void PopulateEditor(GuardProfileView p, bool fillFields)
        {
            if (p == null)
            {
                editorTitle.Text = "选择账号"; editorHint.Text = ""; ruleEnabledCheck.Enabled = false; lowEnabledCheck.Enabled = false; lowAmountBox.Enabled = false; runwayEnabledCheck.Enabled = false; runwayDaysUpDown.Enabled = false; balanceInfoLabel.Text = ""; guardDetailLabel.Text = ""; SaveEditorState(); return;
            }
            if (fillFields)
            {
                populating = true;
                try
                {
                    editorTitle.Text = "编辑账号：#" + p.Id + " " + p.Label;
                    editorHint.Text = p.BoundNow ? "已绑定，保存后设备会刷新该账号余额" : "未绑定卡片：规则可保存，绑定后才监控";
                    ruleEnabledCheck.Checked = p.Enabled;
                    lowEnabledCheck.Checked = p.LowEnabled; lowAmountBox.Text = p.LowEnabled && p.LowMicros > 0 ? MicrosToText(p.LowMicros) : "";
                    runwayEnabledCheck.Checked = p.RunwayDays > 0; runwayDaysUpDown.Value = Math.Max(1, Math.Min(99, p.RunwayDays > 0 ? p.RunwayDays : 3));
                }
                finally { populating = false; }
                editorDirty = false;
            }
            balanceInfoLabel.Text = p.Numeric ? ("最近余额：" + FormatMoneyMicros(p.BalanceMicros) + " " + p.BalanceCurrency) : (p.HasBalance && p.BalanceCurrency.Length > 0 ? ("最近余额无可比较的数值/币种（" + p.BalanceCurrency + "）") : "尚无可用数值余额");
            lowCurrencyLabel.Text = p.Numeric && p.BalanceCurrency.Length > 0 ? p.BalanceCurrency : "—";
            ruleEnabledCheck.Enabled = client.IsConnected && !busy;
            lowEnabledCheck.Enabled = client.IsConnected && !busy && p.Numeric && p.BalanceCurrency.Length > 0;
            runwayEnabledCheck.Enabled = client.IsConnected && !busy; runwayDaysUpDown.Enabled = client.IsConnected && !busy;
            UpdateEditorEnabledState();
            string detail; string t = TrendText(p, out detail);
            string state = p.Reasons.Count == 0 ? (p.Enabled ? (p.BoundNow ? "当前无告警" : "未绑定，未监控") : "告警关闭") : ("当前告警：" + string.Join("、", p.Reasons.Select(ReasonText).ToArray()) + (p.Acked ? "（已确认）" : "（未确认）"));
            guardDetailLabel.Text = state + (detail.Length > 0 ? " · " + detail : (t.Length > 0 ? " · 趋势：" + t : ""));
        }

        private void UpdateEditorEnabledState()
        {
            bool can = client.IsConnected && !busy && selectedId > 0;
            GuardProfileView p = SelectedProfile();
            bool currencyKnown = p != null && p.Numeric && p.BalanceCurrency.Length > 0;
            lowAmountBox.Enabled = can && lowEnabledCheck.Checked && currencyKnown;
        }

        private void SaveEditorState()
        {
            ruleEnabledCheck.Enabled = false; lowEnabledCheck.Enabled = false; lowAmountBox.Enabled = false; runwayEnabledCheck.Enabled = false; runwayDaysUpDown.Enabled = false;
        }

        private async Task SaveSettingsAsync()
        {
            if (busy) return;
            int qs, qe; bool okS = false, okE = false; qs = ParseHHMM(quietStartBox.Text, out okS); qe = ParseHHMM(quietEndBox.Text, out okE);
            if (!okS || !okE) { ShowMessage("静音时段格式应为 HH:MM（00:00–23:59）。", Palette.Red); return; }
            RepeatItem ri = repeatCombo.SelectedItem as RepeatItem; if (ri == null) { ShowMessage("请选择重复提醒间隔。", Palette.Red); return; }
            Dictionary<string, object> args = new Dictionary<string, object>();
            args["autoSound"] = autoSoundCheck.Checked; args["volume"] = (int)volumeUpDown.Value; args["quietEnabled"] = quietCheck.Checked; args["quietStartMin"] = qs; args["quietEndMin"] = qe; args["repeatMinutes"] = ri.Minutes;
            SetBusy(true);
            try
            {
                await client.RequestAsync("guard.set", args, 4000);
                globalDirty = false;
                ShowMessage("提醒设置已保存到设备。试听使用已保存音量。", Palette.Green);
                SetBusy(false); await RefreshStatusAsync(false);
            }
            catch (Exception ex) { ShowMessage(ErrorText(ex), Palette.Red); }
            finally { if (busy) SetBusy(false); }
        }

        private async Task TestSoundAsync()
        {
            if (busy) return;
            if (!audioOk) { ShowMessage("设备音频不可用，无法试听。", Palette.Red); return; }
            PatternItem pi = testPatternCombo.SelectedItem as PatternItem; if (pi == null) return;
            Dictionary<string, object> args = new Dictionary<string, object>(); args["pattern"] = pi.Key;
            SetBusy(true);
            try
            {
                await client.RequestAsync("guard.test", args, 4000);
                int savedVol = (int)volumeUpDown.Value;
                string extra = globalDirty ? "（当前修改未保存，设备使用上次保存的音量）" : "";
                if (!globalDirty && savedVol == 0) extra = "（音量为 0，设备不会发声）";
                ShowMessage("已发送试听音：" + pi.Text + extra, Palette.Blue);
            }
            catch (Exception ex) { ShowMessage(ErrorText(ex), Palette.Red); }
            finally { SetBusy(false); }
        }

        private async Task SaveRuleAsync()
        {
            if (busy) return;
            GuardProfileView p = SelectedProfile(); if (p == null) { ShowMessage("请先选择账号。", Palette.Red); return; }
            bool lowOn = lowEnabledCheck.Checked && lowEnabledCheck.Enabled;
            long lowMicros = 0; string currency = "";
            if (lowOn)
            {
                if (!p.Numeric || p.BalanceCurrency.Length == 0) { ShowMessage("该账号尚无数值余额/币种，请先成功刷新一次余额。", Palette.Red); return; }
                decimal amount;
                if (!decimal.TryParse(lowAmountBox.Text.Trim(), NumberStyles.AllowDecimalPoint | NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out amount) || amount <= 0m) { ShowMessage("低余额阈值必须为正数，例如 10 或 10.50。", Palette.Red); return; }
                decimal micros = amount * 1000000m;
                if (micros != decimal.Truncate(micros)) { ShowMessage("低余额阈值最多 6 位小数。", Palette.Red); return; }
                if (micros > 1000000000000000m) { ShowMessage("低余额阈值超过设备上限（不超过 10 亿币种单位）。", Palette.Red); return; }
                lowMicros = (long)micros; currency = p.BalanceCurrency;
            }
            int runwayDays = runwayEnabledCheck.Checked ? (int)runwayDaysUpDown.Value : 0;
            Dictionary<string, object> args = new Dictionary<string, object>();
            args["profile"] = p.Id; args["enabled"] = ruleEnabledCheck.Checked; args["lowEnabled"] = lowOn; args["lowMicros"] = lowMicros; args["currency"] = currency; args["runwayDays"] = runwayDays;
            SetBusy(true);
            try
            {
                await client.RequestAsync("guard.rule", args, 5000);
                editorDirty = false;
                ShowMessage("账号 #" + p.Id + " 的规则已保存" + (p.BoundNow ? "，设备正在刷新余额并重新评估。" : "；该账号尚未绑定，暂不监控。"), Palette.Green);
                SetBusy(false); await RefreshStatusAsync(false);
            }
            catch (Exception ex) { ShowMessage(ErrorText(ex), Palette.Red); }
            finally { if (busy) SetBusy(false); }
        }

        private async Task AckAllAsync()
        {
            if (busy) return;
            SetBusy(true);
            try
            {
                Dictionary<string, object> r = await client.RequestAsync("guard.ack", null, 4000);
                ShowMessage("已确认全部当前告警（" + JsonHelper.Int(r, "acked", 0) + " 项）；屏幕条件恢复前仍保留提示。", Palette.Green);
                SetBusy(false); await RefreshStatusAsync(false);
            }
            catch (Exception ex) { ShowMessage(ErrorText(ex), Palette.Red); }
            finally { if (busy) SetBusy(false); }
        }

        private class RepeatItem { public int Minutes; public string Text; public RepeatItem(int m, string t) { Minutes = m; Text = t; } public override string ToString() { return Text; } }
        private class PatternItem { public string Key; public string Text; public PatternItem(string k, string t) { Key = k; Text = t; } public override string ToString() { return Text; } }
    }
}

using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.IO.Ports;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows.Forms;

namespace AiQuotaKeyManager
{
    internal static class Palette
    {
        public static readonly Color Bg = Color.FromArgb(244, 247, 251);
        public static readonly Color Navy = Color.FromArgb(15, 35, 61);
        public static readonly Color NavySoft = Color.FromArgb(27, 54, 88);
        public static readonly Color Ink = Color.FromArgb(24, 39, 58);
        public static readonly Color Muted = Color.FromArgb(97, 111, 132);
        public static readonly Color Border = Color.FromArgb(217, 224, 235);
        public static readonly Color Blue = Color.FromArgb(31, 103, 214);
        public static readonly Color BlueHover = Color.FromArgb(24, 88, 190);
        public static readonly Color BluePale = Color.FromArgb(231, 241, 255);
        public static readonly Color Green = Color.FromArgb(15, 138, 86);
        public static readonly Color GreenLight = Color.FromArgb(150, 235, 190);
        public static readonly Color Red = Color.FromArgb(196, 48, 43);
        public static readonly Color Amber = Color.FromArgb(176, 106, 8);
        public static readonly Color Soft = Color.FromArgb(242, 245, 250);
        public static readonly Color GridLine = Color.FromArgb(231, 236, 244);
    }

    internal class CardPanel : Panel
    {
        public Color BorderColor = Palette.Border;
        public CardPanel()
        {
            BackColor = Color.White;
            DoubleBuffered = true;
            ResizeRedraw = true;
            Padding = new Padding(0);
        }
        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            using (Pen pen = new Pen(BorderColor, 1))
                e.Graphics.DrawRectangle(pen, 0, 0, Width - 1, Height - 1);
        }
    }

    internal class PlainButton : Button
    {
        public static Button Make(string text, Color back, Color fore, int width, int height)
        {
            Button b = new Button();
            b.Text = text;
            b.Width = width;
            b.Height = height;
            b.BackColor = back;
            b.ForeColor = fore;
            b.FlatStyle = FlatStyle.Flat;
            b.FlatAppearance.BorderSize = 0;
            b.UseVisualStyleBackColor = false;
            b.Font = new Font("Microsoft YaHei UI", 9F, FontStyle.Regular);
            b.Cursor = Cursors.Hand;
            b.TabStop = true;
            return b;
        }
        public static void SetPrimary(Button b, bool primary)
        {
            b.BackColor = primary ? Palette.Blue : Palette.Soft;
            b.ForeColor = primary ? Color.White : Palette.Ink;
            b.FlatAppearance.MouseOverBackColor = primary ? Palette.BlueHover : Color.FromArgb(229, 235, 244);
        }
    }

    internal static class JsonHelper
    {
        public static Dictionary<string, object> Dict(object o) { return o as Dictionary<string, object>; }
        public static object[] Array(Dictionary<string, object> d, string key)
        {
            object v;
            if (d != null && d.TryGetValue(key, out v)) return v as object[];
            return new object[0];
        }
        public static string Str(Dictionary<string, object> d, string key, string fallback = "")
        {
            object v;
            if (d != null && d.TryGetValue(key, out v) && v != null) return Convert.ToString(v, CultureInfo.InvariantCulture);
            return fallback;
        }
        public static bool Bool(Dictionary<string, object> d, string key, bool fallback = false)
        {
            object v;
            if (d != null && d.TryGetValue(key, out v) && v != null)
            {
                if (v is bool) return (bool)v;
                bool b;
                if (bool.TryParse(Convert.ToString(v, CultureInfo.InvariantCulture), out b)) return b;
            }
            return fallback;
        }
        public static int Int(Dictionary<string, object> d, string key, int fallback = 0)
        {
            object v;
            if (d != null && d.TryGetValue(key, out v) && v != null)
            {
                try { return Convert.ToInt32(v, CultureInfo.InvariantCulture); } catch { return fallback; }
            }
            return fallback;
        }
        public static long Long(Dictionary<string, object> d, string key, long fallback = 0)
        {
            object v;
            if (d != null && d.TryGetValue(key, out v) && v != null)
            {
                try { return Convert.ToInt64(v, CultureInfo.InvariantCulture); } catch { return fallback; }
            }
            return fallback;
        }
    }

    internal class ProtocolException : Exception
    {
        public string Code { get; private set; }
        public string Detail { get; private set; }
        public ProtocolException(string code, string detail = "") : base(string.IsNullOrEmpty(detail) ? code : code + " " + detail) { Code = code; Detail = detail ?? ""; }
    }

    internal class DeviceAccount
    {
        public int Id;
        public string Provider = "";
        public string Label = "";
        public string State = "";
        public string Amount = "";
        public string Currency = "";
        public string Updated = "";
        public bool Usable = true;
        public bool HasAmount = false;
        public List<int> Bound = new List<int>();
    }

    internal class DeviceSlot
    {
        public int Slot;
        public int ProfileId;
        public string Label = "";
        public string Provider = "";
        public bool Ready;
    }

    internal class DeviceSnapshot
    {
        public string Fw = "";
        public int Count;
        public int MaxProfiles;
        public bool Busy;
        public List<DeviceAccount> Accounts = new List<DeviceAccount>();
        public DeviceSlot[] Slots = new DeviceSlot[2];
        public DeviceSnapshot() { Slots[0] = new DeviceSlot(); Slots[1] = new DeviceSlot(); Slots[0].Slot = 0; Slots[1].Slot = 1; }
    }

    internal class AqmClient : IDisposable
    {
        private readonly JavaScriptSerializer serializer = new JavaScriptSerializer();
        private readonly object pendingLock = new object();
        private readonly object writeLock = new object();
        private readonly Dictionary<int, TaskCompletionSource<Dictionary<string, object>>> pending = new Dictionary<int, TaskCompletionSource<Dictionary<string, object>>>();
        private SerialPort port;
        private Thread reader;
        private volatile bool running;
        private int connectionGeneration;
        private int nextRid;
        public event Action<string> Disconnected;
        public bool IsConnected { get { SerialPort p = port; return p != null && p.IsOpen && running; } }
        public AqmClient() { serializer.MaxJsonLength = 1048576; }

        public void Connect(string portName)
        {
            Disconnect();
            SerialPort p = new SerialPort(portName, 115200, Parity.None, 8, StopBits.One);
            p.Encoding = new UTF8Encoding(false);
            p.NewLine = "\n";
            p.ReadTimeout = 350;
            p.WriteTimeout = 1200;
            p.DtrEnable = true;
            p.RtsEnable = false;
            p.Open();
            port = p;
            running = true;
            nextRid = 0;
            int gen = ++connectionGeneration;
            reader = new Thread(delegate() { ReadLoop(p, gen); });
            reader.IsBackground = true;
            reader.Start();
        }

        public void Disconnect()
        {
            running = false;
            connectionGeneration++;
            SerialPort p = port;
            port = null;
            if (p != null)
            {
                try { if (p.IsOpen) p.Close(); } catch { }
                try { p.Dispose(); } catch { }
            }
            FailAll(new IOException("串口连接已断开"));
        }

        private void FailAll(Exception ex)
        {
            lock (pendingLock)
            {
                foreach (KeyValuePair<int, TaskCompletionSource<Dictionary<string, object>>> kv in pending)
                    kv.Value.TrySetException(ex);
                pending.Clear();
            }
        }

        private void ReadLoop(SerialPort p, int generation)
        {
            while (running && generation == connectionGeneration && ReferenceEquals(port, p) && p != null)
            {
                string line;
                try { line = p.ReadLine(); }
                catch (TimeoutException) { continue; }
                catch (Exception ex)
                {
                    if (running && generation == connectionGeneration && ReferenceEquals(port, p))
                    {
                        running = false;
                        FailAll(new IOException("串口读取失败：" + ex.Message, ex));
                        Action<string> h = Disconnected;
                        if (h != null) { try { h(ex.Message); } catch { } }
                    }
                    break;
                }
                if (line == null) continue;
                if (!line.StartsWith("@@AQM ", StringComparison.Ordinal)) continue;
                try
                {
                    Dictionary<string, object> obj = serializer.DeserializeObject(line.Substring(6)) as Dictionary<string, object>;
                    if (obj == null) continue;
                    int rid = JsonHelper.Int(obj, "rid", -1);
                    TaskCompletionSource<Dictionary<string, object>> tcs = null;
                    lock (pendingLock)
                    {
                        if (rid >= 0 && pending.TryGetValue(rid, out tcs)) pending.Remove(rid);
                    }
                    if (tcs != null) tcs.TrySetResult(obj);
                }
                catch { /* malformed diagnostic line; ignore */ }
            }
        }

        public async Task<Dictionary<string, object>> RequestAsync(string op, Dictionary<string, object> args = null, int timeoutMs = 3500)
        {
            SerialPort p = port;
            if (p == null || !p.IsOpen || !running) throw new IOException("设备未连接");
            int rid = Interlocked.Increment(ref nextRid);
            TaskCompletionSource<Dictionary<string, object>> tcs = new TaskCompletionSource<Dictionary<string, object>>();
            lock (pendingLock) pending[rid] = tcs;
            Dictionary<string, object> request = new Dictionary<string, object>();
            request["rid"] = rid;
            request["op"] = op;
            if (args != null) foreach (KeyValuePair<string, object> kv in args) request[kv.Key] = kv.Value;
            string payload = "@@AQM " + serializer.Serialize(request) + "\n";
            try
            {
                lock (writeLock)
                {
                    if (!p.IsOpen) throw new IOException("串口已关闭");
                    byte[] bytes = Encoding.UTF8.GetBytes(payload);
                    if (bytes.Length <= 96) p.Write(payload);
                    else
                    {
                        // HWCDC RX can overrun when a large JSON chunk is pushed as one burst.
                        // Pace 64-byte USB packets; the device's line is only dispatched on newline.
                        for (int sent = 0; sent < bytes.Length; )
                        {
                            int n = Math.Min(64, bytes.Length - sent);
                            p.Write(bytes, sent, n);
                            sent += n;
                            if (sent < bytes.Length) Thread.Sleep(4);
                        }
                    }
                }
            }
            catch
            {
                lock (pendingLock) pending.Remove(rid);
                throw;
            }
            Task timeout = Task.Delay(timeoutMs);
            Task finished = await Task.WhenAny(tcs.Task, timeout).ConfigureAwait(false);
            if (finished != tcs.Task)
            {
                lock (pendingLock) pending.Remove(rid);
                throw new TimeoutException("设备响应超时");
            }
            Dictionary<string, object> response = await tcs.Task.ConfigureAwait(false);
            if (!JsonHelper.Bool(response, "ok", false))
            {
                string err = JsonHelper.Str(response, "error", "unknown_error");
                string detail = "";
                if (err == "size_mismatch") detail = "received=" + JsonHelper.Int(response, "received", -1) + " expected=" + JsonHelper.Int(response, "expected", -1) + " chunks=" + JsonHelper.Int(response, "chunks", -1);
                throw new ProtocolException(err, detail);
            }
            return response;
        }

        public void Dispose() { Disconnect(); }
    }

    internal class ComboItem
    {
        public int Id;
        public string Text;
        public override string ToString() { return Text; }
    }

    internal class MainForm : Form
    {
        private readonly AqmClient client = new AqmClient();
        private readonly JavaScriptSerializer dummy = new JavaScriptSerializer();
        private readonly string capturePath;
        private readonly string initialPort;
        private readonly string settingsPath;
        private readonly System.Windows.Forms.Timer pollTimer = new System.Windows.Forms.Timer();
        private DeviceSnapshot snapshot = new DeviceSnapshot();
        private readonly HashSet<char> labelChars = new HashSet<char>();
        private int selectedId;
        private int pendingBindSlot = -1;
        private bool addMode = true;
        private string selectedLabelOriginal = "";
        private bool populating;
        private bool refreshing;
        private bool connecting;
        private bool closing;
        private string firmware = "";
        private int maxProfiles = 16;

        // header
        private Panel headerPanel;
        private FlowLayoutPanel headerFlow;
        private ComboBox portCombo;
        private Button refreshPortsBtn;
        private Button connectBtn;
        private Button photoManagerBtn;
        private Button wifiManagerBtn;
        private Button guardManagerBtn;
        private Label connStatusLabel;
        // list
        private DataGridView accountsGrid;
        private Label listTitle;
        private Label listSubtitle;
        private Label listHint;
        private Button newAccountBtn;
        // editor
        private Panel leftInnerPanel;
        private CardPanel rightCard;
        private Label editorTitle;
        private Label editorSubtitle;
        private ComboBox providerCombo;
        private TextBox aliasBox;
        private Label aliasHint;
        private TextBox keyBox;
        private Button pasteKeyBtn;
        private CheckBox showKeyCheck;
        private Label keyLabel;
        private Label keyHint;
        private Label editorStatus;
        private Button saveBtn;
        private Button deleteBtn;
        private Button refreshAccountBtn;
        private Label editorMessage;
        // slots
        private CardPanel[] slotCards = new CardPanel[2];
        private Label[] slotTitles = new Label[2];
        private Label[] slotAliasLabels = new Label[2];
        private Label[] slotStateLabels = new Label[2];
        private Label[] slotNoteLabels = new Label[2];
        private ComboBox[] slotCombos = new ComboBox[2];
        private Button[] slotRefreshBtns = new Button[2];
        private Label footerLabel;

        public MainForm(string capturePath, string initialPort)
        {
            this.capturePath = capturePath;
            this.initialPort = initialPort;
            string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "AiQuotaMeterKeyManager");
            settingsPath = Path.Combine(dir, "settings.txt");
            BuildUi();
            Load += OnLoadUi;
            Shown += OnShownUi;
        }

        private Font F(float size, FontStyle style = FontStyle.Regular)
        {
            return new Font("Microsoft YaHei UI", size, style);
        }

        private void BuildUi()
        {
            Text = "AIQuotaMeter 密钥管理器";
            Font = F(9F);
            BackColor = Palette.Bg;
            ForeColor = Palette.Ink;
            StartPosition = FormStartPosition.CenterScreen;
            ClientSize = new Size(1280, 760);
            MinimumSize = new Size(1240, 700);
            DoubleBuffered = true;
            KeyPreview = true;

            TableLayoutPanel root = new TableLayoutPanel();
            root.Dock = DockStyle.Fill;
            root.ColumnCount = 1;
            root.RowCount = 3;
            root.RowStyles.Add(new RowStyle(SizeType.Absolute, 72));
            root.RowStyles.Add(new RowStyle(SizeType.Percent, 100));
            root.RowStyles.Add(new RowStyle(SizeType.Absolute, 146));
            root.Margin = new Padding(0);
            root.Padding = new Padding(0);
            root.BackColor = Palette.Bg;
            Controls.Add(root);

            BuildHeader(root);
            BuildBody(root);
            BuildSlots(root);

            footerLabel = new Label();
            footerLabel.Text = "本地 USB 串口管理 · API Key 只经 USB 写入设备，不在上位机保存、不回显 · 关闭窗口即释放串口";
            footerLabel.AutoSize = true;
            footerLabel.ForeColor = Palette.Muted;
            footerLabel.Font = F(8F);
            HeaderPanelResize(this, EventArgs.Empty);
            headerPanel.Resize += HeaderPanelResize;
        }

        private void BuildHeader(TableLayoutPanel root)
        {
            headerPanel = new Panel();
            headerPanel.Dock = DockStyle.Fill;
            headerPanel.BackColor = Palette.Navy;
            headerPanel.Margin = new Padding(0);
            root.Controls.Add(headerPanel, 0, 0);

            Label brand = new Label();
            brand.Text = "AIQuotaMeter 密钥管理";
            brand.AutoSize = true;
            brand.ForeColor = Color.White;
            brand.Font = F(15F, FontStyle.Bold);
            brand.Location = new Point(22, 11);
            headerPanel.Controls.Add(brand);
            Label sub = new Label();
            sub.Text = "本地 USB 串口 · DeepSeek / xixiapi 多账号密钥与余额卡绑定";
            sub.AutoSize = true;
            sub.ForeColor = Color.FromArgb(184, 201, 224);
            sub.Font = F(8.5F);
            sub.Location = new Point(24, 43);
            headerPanel.Controls.Add(sub);

            headerFlow = new FlowLayoutPanel();
            headerFlow.FlowDirection = FlowDirection.LeftToRight;
            headerFlow.WrapContents = false;
            headerFlow.AutoSize = true;
            headerFlow.BackColor = Palette.Navy;
            headerFlow.Padding = new Padding(0);
            headerFlow.Margin = new Padding(0);
            headerFlow.Anchor = AnchorStyles.Top | AnchorStyles.Right;

            Label pl = new Label();
            pl.Text = "串口";
            pl.AutoSize = true;
            pl.ForeColor = Color.FromArgb(211, 222, 238);
            pl.Font = F(9F);
            pl.Margin = new Padding(0, 9, 7, 0);
            headerFlow.Controls.Add(pl);

            portCombo = new ComboBox();
            portCombo.DropDownStyle = ComboBoxStyle.DropDownList;
            portCombo.Width = 94;
            portCombo.Font = F(9.5F);
            portCombo.Margin = new Padding(0, 4, 6, 0);
            headerFlow.Controls.Add(portCombo);

            refreshPortsBtn = PlainButton.Make("刷新", Color.FromArgb(45, 72, 106), Color.White, 58, 31);
            refreshPortsBtn.Margin = new Padding(0, 2, 6, 0);
            headerFlow.Controls.Add(refreshPortsBtn);

            connectBtn = PlainButton.Make("连接", Palette.Blue, Color.White, 82, 31);
            connectBtn.Margin = new Padding(0, 2, 10, 0);
            headerFlow.Controls.Add(connectBtn);

            wifiManagerBtn = PlainButton.Make("WiFi 配网", Color.FromArgb(66, 99, 158), Color.White, 86, 31);
            wifiManagerBtn.Margin = new Padding(0, 2, 8, 0);
            wifiManagerBtn.Click += delegate { OpenWifiManager(); };
            headerFlow.Controls.Add(wifiManagerBtn);

            guardManagerBtn = PlainButton.Make("余额守护", Color.FromArgb(140, 88, 24), Color.White, 86, 31);
            guardManagerBtn.Margin = new Padding(0, 2, 8, 0);
            guardManagerBtn.Click += delegate { OpenGuardManager(); };
            headerFlow.Controls.Add(guardManagerBtn);

            photoManagerBtn = PlainButton.Make("相框 / 文件", Color.FromArgb(22, 122, 112), Color.White, 104, 31);
            photoManagerBtn.Margin = new Padding(0, 2, 10, 0);
            photoManagerBtn.Click += delegate { OpenPhotoManager(); };
            headerFlow.Controls.Add(photoManagerBtn);

            connStatusLabel = new Label();
            connStatusLabel.AutoSize = false;
            connStatusLabel.Width = 170;
            connStatusLabel.Height = 27;
            connStatusLabel.TextAlign = ContentAlignment.MiddleLeft;
            connStatusLabel.Text = "● 未连接";
            connStatusLabel.ForeColor = Color.FromArgb(255, 190, 190);
            connStatusLabel.Font = F(9F, FontStyle.Bold);
            connStatusLabel.Margin = new Padding(0, 3, 0, 0);
            headerFlow.Controls.Add(connStatusLabel);

            headerPanel.Controls.Add(headerFlow);
            refreshPortsBtn.Click += delegate { RefreshPorts(); };
            connectBtn.Click += async delegate { await ToggleConnectionAsync(); };
        }

        private void OpenGuardManager()
        {
            if (!client.IsConnected) { ShowWarning("请先连接设备，再打开余额守护。"); return; }
            GuardManagerForm f = new GuardManagerForm(client);
            f.Show(this);
        }

        private void OpenWifiManager()
        {
            if (!client.IsConnected) { ShowWarning("请先连接设备，再打开 WiFi 配网。"); return; }
            WifiManagerForm f = new WifiManagerForm(client);
            f.Show(this);
        }

        private void OpenPhotoManager()
        {
            if (!client.IsConnected) { ShowWarning("请先连接设备，再打开相框与文件管理。"); return; }
            PhotoManagerForm f = new PhotoManagerForm(client);
            f.Show(this);
        }

        private void HeaderPanelResize(object sender, EventArgs e)
        {
            if (headerPanel == null || headerFlow == null) return;
            headerFlow.Location = new Point(Math.Max(370, headerPanel.ClientSize.Width - headerFlow.PreferredSize.Width - 16), 15);
        }

        private void BuildBody(TableLayoutPanel root)
        {
            Panel bodyHost = new Panel();
            bodyHost.Dock = DockStyle.Fill;
            bodyHost.Padding = new Padding(16, 14, 16, 10);
            bodyHost.BackColor = Palette.Bg;
            bodyHost.Margin = new Padding(0);
            root.Controls.Add(bodyHost, 0, 1);

            TableLayoutPanel cols = new TableLayoutPanel();
            cols.Dock = DockStyle.Fill;
            cols.ColumnCount = 2;
            cols.RowCount = 1;
            cols.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 62F));
            cols.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 38F));
            cols.RowStyles.Add(new RowStyle(SizeType.Percent, 100F));
            cols.BackColor = Palette.Bg;
            cols.Margin = new Padding(0);
            bodyHost.Controls.Add(cols);

            CardPanel leftCard = new CardPanel();
            leftCard.Dock = DockStyle.Fill;
            leftCard.Margin = new Padding(0, 0, 8, 0);
            cols.Controls.Add(leftCard, 0, 0);

            Panel leftInner = new Panel();
            leftInnerPanel = leftInner;
            leftInner.Dock = DockStyle.Fill;
            leftInner.BackColor = Color.White;
            leftInner.Padding = new Padding(0);
            leftCard.Controls.Add(leftInner);

            listTitle = new Label();
            listTitle.Text = "账号列表";
            listTitle.Font = F(11F, FontStyle.Bold);
            listTitle.ForeColor = Palette.Ink;
            listTitle.AutoSize = true;
            listTitle.Location = new Point(18, 14);
            leftInner.Controls.Add(listTitle);

            listSubtitle = new Label();
            listSubtitle.Text = "选中后改别名/换 Key；别名支持英文数字及设备已收录中文（如：备用、账号）。";
            listSubtitle.Font = F(8.5F);
            listSubtitle.ForeColor = Palette.Muted;
            listSubtitle.AutoSize = false;
            listSubtitle.AutoEllipsis = true;
            listSubtitle.Location = new Point(18, 41);
            leftInner.Controls.Add(listSubtitle);

            newAccountBtn = PlainButton.Make("＋ 新增账号", Palette.Blue, Color.White, 112, 32);
            newAccountBtn.Anchor = AnchorStyles.Top | AnchorStyles.Right;
            newAccountBtn.Click += delegate { EnterAddMode(); };
            leftInner.Controls.Add(newAccountBtn);

            listHint = new Label();
            listHint.Text = "";
            listHint.Font = F(8.5F);
            listHint.ForeColor = Palette.Muted;
            listHint.AutoSize = true;
            listHint.Location = new Point(18, 64);
            leftInner.Controls.Add(listHint);

            accountsGrid = new DataGridView();
            accountsGrid.Location = new Point(18, 88);
            accountsGrid.Size = new Size(600, 300);
            accountsGrid.Anchor = AnchorStyles.Top | AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right;
            accountsGrid.AllowUserToAddRows = false;
            accountsGrid.AllowUserToDeleteRows = false;
            accountsGrid.AllowUserToResizeRows = false;
            accountsGrid.AllowUserToResizeColumns = false;
            accountsGrid.ReadOnly = true;
            accountsGrid.MultiSelect = false;
            accountsGrid.SelectionMode = DataGridViewSelectionMode.FullRowSelect;
            accountsGrid.RowHeadersVisible = false;
            accountsGrid.BorderStyle = BorderStyle.None;
            accountsGrid.BackgroundColor = Color.White;
            accountsGrid.GridColor = Palette.GridLine;
            accountsGrid.EnableHeadersVisualStyles = false;
            accountsGrid.ColumnHeadersBorderStyle = DataGridViewHeaderBorderStyle.Single;
            accountsGrid.ColumnHeadersHeight = 34;
            accountsGrid.RowTemplate.Height = 35;
            accountsGrid.AutoSizeRowsMode = DataGridViewAutoSizeRowsMode.None;
            accountsGrid.DefaultCellStyle.Font = F(9.5F);
            accountsGrid.DefaultCellStyle.ForeColor = Palette.Ink;
            accountsGrid.DefaultCellStyle.BackColor = Color.White;
            accountsGrid.DefaultCellStyle.SelectionBackColor = Palette.BluePale;
            accountsGrid.DefaultCellStyle.SelectionForeColor = Palette.Ink;
            accountsGrid.DefaultCellStyle.Padding = new Padding(4, 0, 4, 0);
            accountsGrid.ColumnHeadersDefaultCellStyle.BackColor = Color.FromArgb(247, 249, 252);
            accountsGrid.ColumnHeadersDefaultCellStyle.ForeColor = Palette.Muted;
            accountsGrid.ColumnHeadersDefaultCellStyle.Font = F(8.5F, FontStyle.Bold);
            accountsGrid.ColumnHeadersDefaultCellStyle.SelectionBackColor = Color.FromArgb(247, 249, 252);
            accountsGrid.ColumnHeadersDefaultCellStyle.SelectionForeColor = Palette.Muted;

            DataGridViewTextBoxColumn cAlias = new DataGridViewTextBoxColumn();
            cAlias.Name = "alias"; cAlias.HeaderText = "账号别名"; cAlias.AutoSizeMode = DataGridViewAutoSizeColumnMode.Fill; cAlias.FillWeight = 34; cAlias.MinimumWidth = 130;
            DataGridViewTextBoxColumn cProvider = new DataGridViewTextBoxColumn();
            cProvider.Name = "provider"; cProvider.HeaderText = "类型"; cProvider.Width = 82;
            DataGridViewTextBoxColumn cBound = new DataGridViewTextBoxColumn();
            cBound.Name = "bound"; cBound.HeaderText = "绑定卡片"; cBound.Width = 70;
            DataGridViewTextBoxColumn cState = new DataGridViewTextBoxColumn();
            cState.Name = "state"; cState.HeaderText = "状态"; cState.Width = 78;
            DataGridViewTextBoxColumn cBalance = new DataGridViewTextBoxColumn();
            cBalance.Name = "balance"; cBalance.HeaderText = "最近成功余额（原始精度）"; cBalance.AutoSizeMode = DataGridViewAutoSizeColumnMode.Fill; cBalance.FillWeight = 36; cBalance.MinimumWidth = 145;
            accountsGrid.Columns.AddRange(new DataGridViewColumn[] { cAlias, cProvider, cBound, cState, cBalance });
            accountsGrid.SelectionChanged += delegate { if (!populating && accountsGrid.SelectedRows.Count > 0) SelectRowAccount(); };
            leftInner.Controls.Add(accountsGrid);

            leftInner.Resize += delegate { LayoutLeftContent(); };

            rightCard = new CardPanel();
            rightCard.Dock = DockStyle.Fill;
            rightCard.Margin = new Padding(0);
            cols.Controls.Add(rightCard, 1, 0);
            BuildEditor();

            footerLabel = new Label();
            footerLabel.Text = "本地 USB 串口工具 · Key 仅在写入时经过串口，不在上位机落盘、日志或回传";
            footerLabel.AutoSize = true;
            footerLabel.ForeColor = Palette.Muted;
            footerLabel.Font = F(8F);
            footerLabel.Visible = false;
            rightCard.Controls.Add(footerLabel);
        }

        private void LayoutLeftContent()
        {
            if (leftInnerPanel == null || newAccountBtn == null) return;
            int W = leftInnerPanel.ClientSize.Width;
            newAccountBtn.Location = new Point(Math.Max(130, W - 18 - newAccountBtn.Width), 12);
            int gridW = Math.Max(100, W - 36);
            int gridH = Math.Max(80, leftInnerPanel.ClientSize.Height - 88 - 12);
            accountsGrid.Size = new Size(gridW, gridH);
            listSubtitle.Width = Math.Max(100, gridW - 128);
            listSubtitle.Location = new Point(18, 41);
            listHint.MaximumSize = new Size(Math.Max(150, gridW), 38);
        }

        private void LayoutAll()
        {
            LayoutLeftContent();
            LayoutEditor();
            if (headerPanel != null) HeaderPanelResize(headerPanel, EventArgs.Empty);
            for (int i = 0; i < 2; ++i) LayoutSlotCard(i);
        }

        private Label AddRightLabel(string text, int x, int y, float size = 9F, Color? color = null)
        {
            Label l = new Label();
            l.Text = text;
            l.AutoSize = true;
            l.Font = F(size);
            l.ForeColor = color ?? Palette.Ink;
            l.Location = new Point(x, y);
            rightCard.Controls.Add(l);
            return l;
        }

        private void BuildEditor()
        {
            editorTitle = AddRightLabel("新增账号", 20, 14, 11F, Palette.Ink);
            editorTitle.Font = F(11F, FontStyle.Bold);
            editorSubtitle = AddRightLabel("填写账号信息，Key 只在保存时经 USB 写入设备。", 20, 42, 8.5F, Palette.Muted);

            AddRightLabel("类型", 20, 80, 9F, Palette.Ink);
            providerCombo = new ComboBox();
            providerCombo.DropDownStyle = ComboBoxStyle.DropDownList;
            providerCombo.Font = F(9.5F);
            providerCombo.Items.Add("DeepSeek（官方）");
            providerCombo.Items.Add("xixiapi（API 中转站）");
            providerCombo.Location = new Point(92, 76);
            providerCombo.Width = 290;
            rightCard.Controls.Add(providerCombo);

            AddRightLabel("别名", 20, 121, 9F, Palette.Ink);
            aliasBox = new TextBox();
            aliasBox.Font = F(10F);
            aliasBox.BorderStyle = BorderStyle.FixedSingle;
            aliasBox.Location = new Point(92, 117);
            aliasBox.Width = 290;
            aliasBox.MaxLength = 24;
            rightCard.Controls.Add(aliasBox);
            aliasHint = AddRightLabel("留空自动名 DeepSeek N / xixiapi N；最长约 7 个汉字。", 92, 145, 8F, Palette.Muted);

            keyLabel = AddRightLabel("API Key", 20, 181, 9F, Palette.Ink);
            keyBox = new TextBox();
            keyBox.Font = F(10F);
            keyBox.BorderStyle = BorderStyle.FixedSingle;
            keyBox.Location = new Point(92, 177);
            keyBox.Width = 218;
            keyBox.UseSystemPasswordChar = true;
            keyBox.MaxLength = 199;
            rightCard.Controls.Add(keyBox);

            pasteKeyBtn = PlainButton.Make("粘贴", Palette.Soft, Palette.Ink, 68, 28);
            pasteKeyBtn.Location = new Point(318, 177);
            pasteKeyBtn.Click += delegate { PasteKeyFromClipboard(); };
            rightCard.Controls.Add(pasteKeyBtn);

            showKeyCheck = new CheckBox();
            showKeyCheck.Text = "显示 Key";
            showKeyCheck.AutoSize = true;
            showKeyCheck.Font = F(8.5F);
            showKeyCheck.ForeColor = Palette.Muted;
            showKeyCheck.Location = new Point(92, 205);
            showKeyCheck.CheckedChanged += delegate { keyBox.UseSystemPasswordChar = !showKeyCheck.Checked; };
            rightCard.Controls.Add(showKeyCheck);

            keyHint = AddRightLabel("添加时必填；编辑时留空=不换 Key。", 172, 207, 8F, Palette.Muted);

            Panel sep = new Panel();
            sep.BackColor = Palette.GridLine;
            sep.Height = 1;
            sep.Location = new Point(20, 242);
            sep.Width = 360;
            sep.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            rightCard.Controls.Add(sep);

            editorStatus = new Label();
            editorStatus.AutoSize = false;
            editorStatus.Font = F(9F);
            editorStatus.ForeColor = Palette.Ink;
            editorStatus.BackColor = Palette.Soft;
            editorStatus.Padding = new Padding(10, 8, 10, 8);
            editorStatus.Location = new Point(20, 254);
            editorStatus.Size = new Size(360, 52);
            editorStatus.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            editorStatus.Text = "新账号尚未保存。填写后点击“保存新账号”；随后在下方选择绑定左卡或右卡。";
            rightCard.Controls.Add(editorStatus);

            saveBtn = PlainButton.Make("保存新账号", Palette.Blue, Color.White, 150, 36);
            saveBtn.Font = F(9.5F, FontStyle.Bold);
            saveBtn.Location = new Point(20, 322);
            saveBtn.Click += async delegate { await SaveAccountAsync(); };
            rightCard.Controls.Add(saveBtn);

            deleteBtn = PlainButton.Make("删除账号", Color.FromArgb(253, 235, 235), Palette.Red, 104, 36);
            deleteBtn.Location = new Point(178, 322);
            deleteBtn.Click += async delegate { await DeleteSelectedAsync(); };
            rightCard.Controls.Add(deleteBtn);

            refreshAccountBtn = PlainButton.Make("立即刷新", Palette.Soft, Palette.Ink, 82, 36);
            refreshAccountBtn.Location = new Point(290, 322);
            refreshAccountBtn.Click += async delegate { await RefreshSelectedNowAsync(); };
            rightCard.Controls.Add(refreshAccountBtn);

            editorMessage = new Label();
            editorMessage.AutoSize = false;
            editorMessage.Font = F(8.5F);
            editorMessage.ForeColor = Palette.Muted;
            editorMessage.Location = new Point(20, 374);
            editorMessage.Size = new Size(360, 46);
            editorMessage.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            editorMessage.Text = "提示：Key 不回显；编辑已有账号时留空即可保留原 Key。";
            rightCard.Controls.Add(editorMessage);

            rightCard.Resize += delegate { LayoutEditor(); };
            deleteBtn.Visible = false;
            refreshAccountBtn.Visible = false;
            providerCombo.SelectedIndex = 0;
        }

        private void LayoutEditor()
        {
            if (rightCard == null || providerCombo == null) return;
            int W = rightCard.ClientSize.Width;
            int right = W - 20;
            int fieldX = 92;
            providerCombo.Width = Math.Max(120, right - fieldX);
            aliasBox.Width = Math.Max(120, right - fieldX);
            pasteKeyBtn.Left = right - pasteKeyBtn.Width;
            keyBox.Width = Math.Max(80, pasteKeyBtn.Left - 8 - fieldX);
            aliasHint.MaximumSize = new Size(Math.Max(120, right - fieldX), 30);
            keyHint.MaximumSize = new Size(Math.Max(120, right - 172), 30);
            editorSubtitle.MaximumSize = new Size(Math.Max(150, right - 20), 30);
            int content = Math.Max(280, right - 20);
            int gap = 8;
            int rw = 82;
            int dw = 100;
            int sw = content - rw - dw - gap * 2;
            saveBtn.Width = sw; saveBtn.Left = 20;
            deleteBtn.Width = dw; deleteBtn.Left = saveBtn.Right + gap;
            refreshAccountBtn.Width = rw; refreshAccountBtn.Left = deleteBtn.Right + gap;
            editorMessage.Width = content;
            editorStatus.Width = content;
            foreach (Control c in rightCard.Controls) if (c is Panel && c.Height == 1) c.Width = content;
        }

        private void BuildSlots(TableLayoutPanel root)
        {
            Panel slotHost = new Panel();
            slotHost.Dock = DockStyle.Fill;
            slotHost.BackColor = Palette.Bg;
            slotHost.Padding = new Padding(16, 0, 16, 12);
            slotHost.Margin = new Padding(0);
            root.Controls.Add(slotHost, 0, 2);

            TableLayoutPanel slotLayout = new TableLayoutPanel();
            slotLayout.Dock = DockStyle.Fill;
            slotLayout.ColumnCount = 2;
            slotLayout.RowCount = 1;
            slotLayout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50F));
            slotLayout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50F));
            slotLayout.RowStyles.Add(new RowStyle(SizeType.Percent, 100F));
            slotLayout.BackColor = Palette.Bg;
            slotHost.Controls.Add(slotLayout);

            for (int i = 0; i < 2; ++i)
            {
                CardPanel card = new CardPanel();
                card.Dock = DockStyle.Fill;
                card.Margin = new Padding(i == 0 ? 0 : 8, 0, i == 0 ? 8 : 0, 0);
                slotCards[i] = card;
                slotLayout.Controls.Add(card, i, 0);

                Label title = new Label();
                title.Text = i == 0 ? "左余额卡" : "右余额卡";
                title.AutoSize = true;
                title.Font = F(10F, FontStyle.Bold);
                title.ForeColor = Palette.Ink;
                title.Location = new Point(18, 11);
                slotTitles[i] = title;
                card.Controls.Add(title);

                Label alias = new Label();
                alias.AutoSize = false;
                alias.AutoEllipsis = true;
                alias.Font = F(8.8F);
                alias.ForeColor = Palette.Muted;
                alias.Location = new Point(18, 35);
                alias.Size = new Size(300, 20);
                alias.Text = "未绑定账号";
                slotAliasLabels[i] = alias;
                card.Controls.Add(alias);

                Label state = new Label();
                state.AutoSize = false;
                state.TextAlign = ContentAlignment.MiddleRight;
                state.Font = F(8.5F, FontStyle.Bold);
                state.ForeColor = Palette.Muted;
                state.Location = new Point(330, 11);
                state.Size = new Size(140, 22);
                state.Anchor = AnchorStyles.Top | AnchorStyles.Right;
                state.Text = "未绑定";
                slotStateLabels[i] = state;
                card.Controls.Add(state);

                ComboBox combo = new ComboBox();
                combo.DropDownStyle = ComboBoxStyle.DropDownList;
                combo.Font = F(9F);
                combo.Location = new Point(18, 64);
                combo.Width = 300;
                combo.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
                slotCombos[i] = combo;
                card.Controls.Add(combo);

                int idx = i; // C#5: capture a per-card copy, never the loop variable (after the loop i == 2)
                Button refresh = PlainButton.Make("立即刷新", Palette.Soft, Palette.Ink, 84, 28);
                refresh.Anchor = AnchorStyles.Top | AnchorStyles.Right;
                refresh.Click += async delegate { await RefreshSlotAsync(idx, true); };
                slotRefreshBtns[i] = refresh;
                card.Controls.Add(refresh);

                Label note = new Label();
                note.AutoSize = false;
                note.AutoEllipsis = true;
                note.Font = F(8.2F);
                note.ForeColor = Palette.Muted;
                note.Location = new Point(18, 99);
                note.Size = new Size(500, 20);
                note.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
                note.Text = "选择账号后自动绑定并刷新";
                slotNoteLabels[i] = note;
                card.Controls.Add(note);

                combo.SelectedIndexChanged += async delegate { await OnSlotComboChangedAsync(idx); };
                card.Resize += delegate { LayoutSlotCard(idx); };
            }
        }

        private void LayoutSlotCard(int i)
        {
            CardPanel card = slotCards[i];
            if (card == null) return;
            Button rb = slotRefreshBtns[i];
            ComboBox cb = slotCombos[i];
            int W = card.ClientSize.Width;
            rb.Location = new Point(Math.Max(100, W - 18 - rb.Width), 64);
            cb.Width = Math.Max(80, rb.Left - 12 - 18);
            slotAliasLabels[i].Width = Math.Max(100, W - 36 - 150);
            slotStateLabels[i].Left = Math.Max(100, W - 18 - slotStateLabels[i].Width);
            slotNoteLabels[i].Width = Math.Max(100, W - 36);
        }

        private void OnLoadUi(object sender, EventArgs e)
        {
            RefreshPorts();
            LayoutAll();
            UpdateSlotButtons();
        }

        private async void OnShownUi(object sender, EventArgs e)
        {
            LayoutAll();
            client.Disconnected += OnClientDisconnected;
            pollTimer.Interval = 2000;
            pollTimer.Tick += async delegate { await PollTickAsync(); };
            pollTimer.Start();
            if (!string.IsNullOrEmpty(capturePath))
            {
                await Task.Delay(600);
                if (string.IsNullOrEmpty(initialPort) && portCombo.Items.Count > 0) portCombo.SelectedIndex = 0;
                await ToggleConnectionAsync();
                await Task.Delay(3500);
                CaptureToFile(capturePath);
                closing = true;
                Close();
                return;
            }
            if (portCombo.Items.Count > 0)
            {
                await Task.Delay(180);
                await ToggleConnectionAsync();
            }
        }

        private void CaptureToFile(string path)
        {
            try
            {
                Rectangle rect = new Rectangle(0, 0, Width, Height);
                using (Bitmap bmp = new Bitmap(Width, Height))
                {
                    DrawToBitmap(bmp, rect);
                    bmp.Save(path, ImageFormat.Png);
                }
            }
            catch { }
        }

        private void LoadLastPort()
        {
            try
            {
                if (File.Exists(settingsPath))
                {
                    string s = File.ReadAllText(settingsPath).Trim();
                    if (s.Length > 0) initialPortRemembered = s;
                }
            }
            catch { }
        }
        private string initialPortRemembered = "";

        private void SaveLastPort(string portName)
        {
            try
            {
                string dir = Path.GetDirectoryName(settingsPath);
                if (!Directory.Exists(dir)) Directory.CreateDirectory(dir);
                File.WriteAllText(settingsPath, portName);
            }
            catch { }
        }

        private static int PortNumber(string name)
        {
            if (name == null) return int.MaxValue;
            string digits = new string(name.Where(char.IsDigit).ToArray());
            int n;
            return int.TryParse(digits, out n) ? n : int.MaxValue;
        }

        private void RefreshPorts()
        {
            string previous = portCombo.SelectedItem as string;
            if (string.IsNullOrEmpty(previous)) previous = !string.IsNullOrEmpty(initialPort) ? initialPort : initialPortRemembered;
            string[] names = SerialPort.GetPortNames();
            Array.Sort(names, delegate(string a, string b) { int c = PortNumber(a).CompareTo(PortNumber(b)); return c != 0 ? c : string.CompareOrdinal(a, b); });
            portCombo.Items.Clear();
            foreach (string n in names) portCombo.Items.Add(n);
            if (names.Length == 0)
            {
                SetConnStatus("● 未发现串口", Color.FromArgb(255, 190, 190));
                return;
            }
            int idx = -1;
            if (!string.IsNullOrEmpty(previous)) idx = Array.IndexOf(names, previous);
            if (idx < 0) idx = 0;
            portCombo.SelectedIndex = idx;
            if (!client.IsConnected && !connecting) SetConnStatus("● 未连接", Color.FromArgb(255, 190, 190));
        }

        private void SetConnStatus(string text, Color color)
        {
            connStatusLabel.Text = text;
            connStatusLabel.ForeColor = color;
        }

        private async Task ToggleConnectionAsync()
        {
            if (connecting) return;
            if (client.IsConnected)
            {
                client.Disconnect();
                OnDisconnectedUi();
                return;
            }
            if (portCombo.SelectedItem == null)
            {
                ShowWarning("未找到可用串口。请确认设备已通过 USB 接好，然后点击“刷新”。");
                return;
            }
            string portName = Convert.ToString(portCombo.SelectedItem);
            connecting = true;
            connectBtn.Enabled = false;
            refreshPortsBtn.Enabled = false;
            SetConnStatus("● 连接中…", Color.FromArgb(255, 223, 150));
            try
            {
                client.Connect(portName);
                Dictionary<string, object> hello = await client.RequestAsync("hello", null, 2600);
                firmware = JsonHelper.Str(hello, "fw", "?");
                maxProfiles = JsonHelper.Int(hello, "maxProfiles", 16);
                labelChars.Clear();
                string chars = JsonHelper.Str(hello, "labelChars", "");
                foreach (char ch in chars) labelChars.Add(ch);
                SaveLastPort(portName);
                SetConnStatus("● 已连接 · v" + firmware, Palette.GreenLight);
                connectBtn.Text = "断开";
                await RefreshStateAsync(false);
                ClearMessage();
                SetBusy(false, "");
            }
            catch (Exception ex)
            {
                try { client.Disconnect(); } catch { }
                SetConnStatus("● 未连接", Color.FromArgb(255, 190, 190));
                connectBtn.Text = "连接";
                MessageBox.Show(this, "无法连接设备：" + FriendlyError(ex) + "\r\n\r\n请检查：\r\n• USB 线已接好、串口号是否正确（可点“刷新”）\r\n• 没有别的串口工具/Arduino 串口监视器占用该端口\r\n• 设备已运行带密钥管理协议的新固件（本工具对应 v0.7.0 及以上）。", "连接失败", MessageBoxButtons.OK, MessageBoxIcon.Warning);
            }
            finally
            {
                connecting = false;
                connectBtn.Enabled = true;
                refreshPortsBtn.Enabled = true;
            }
        }

        private void OnClientDisconnected(string reason)
        {
            if (closing || IsDisposed) return;
            try
            {
                BeginInvoke(new Action(delegate { OnDisconnectedUi(); ShowEditorMessage("设备连接已断开，请重新连接。", true); }));
            }
            catch { }
        }

        private void OnDisconnectedUi()
        {
            if (closing) return;
            SetConnStatus("● 未连接", Color.FromArgb(255, 190, 190));
            connectBtn.Text = "连接";
            connectBtn.Enabled = true;
            UpdateSlotButtons();
        }

        private async Task PollTickAsync()
        {
            if (closing || !client.IsConnected || refreshing || connecting) return;
            await RefreshStateAsync(false);
        }

        private async Task RefreshStateAsync(bool showErrors)
        {
            if (!client.IsConnected || refreshing) return;
            refreshing = true;
            try
            {
                Dictionary<string, object> resp = await client.RequestAsync("list", null, 2600);
                snapshot = ParseSnapshot(resp);
                ApplySnapshot();
            }
            catch (TimeoutException)
            {
                // transient while device handles a manual refresh; next timer tick retries
            }
            catch (Exception ex)
            {
                if (showErrors) ShowWarning(FriendlyError(ex));
                if (!(ex is ProtocolException) && !(ex is TimeoutException) && client.IsConnected)
                {
                    try { client.Disconnect(); } catch { }
                    OnDisconnectedUi();
                }
            }
            finally { refreshing = false; }
        }

        private DeviceSnapshot ParseSnapshot(Dictionary<string, object> resp)
        {
            DeviceSnapshot s = new DeviceSnapshot();
            s.Fw = JsonHelper.Str(resp, "fw", firmware);
            s.Count = JsonHelper.Int(resp, "count", 0);
            s.MaxProfiles = JsonHelper.Int(resp, "maxProfiles", maxProfiles);
            s.Busy = JsonHelper.Bool(resp, "busy", false);
            foreach (object o in JsonHelper.Array(resp, "accounts"))
            {
                Dictionary<string, object> d = JsonHelper.Dict(o);
                if (d == null) continue;
                DeviceAccount a = new DeviceAccount();
                a.Id = JsonHelper.Int(d, "id");
                a.Provider = JsonHelper.Str(d, "provider");
                a.Label = JsonHelper.Str(d, "label");
                a.State = JsonHelper.Str(d, "state", "idle");
                a.Usable = JsonHelper.Bool(d, "usable", true);
                object dummyVal;
                if (d.TryGetValue("amount", out dummyVal) && dummyVal != null && !(dummyVal is DBNull))
                {
                    a.Amount = JsonHelper.Str(d, "amount"); a.Currency = JsonHelper.Str(d, "currency"); a.Updated = JsonHelper.Str(d, "updated"); a.HasAmount = true;
                }
                foreach (object b in JsonHelper.Array(d, "bound")) { try { a.Bound.Add(Convert.ToInt32(b, CultureInfo.InvariantCulture)); } catch { } }
                s.Accounts.Add(a);
            }
            object[] slots = JsonHelper.Array(resp, "slots");
            for (int i = 0; i < 2; ++i)
            {
                DeviceSlot ds = new DeviceSlot(); ds.Slot = i;
                if (i < slots.Length)
                {
                    Dictionary<string, object> sd = JsonHelper.Dict(slots[i]);
                    ds.Ready = JsonHelper.Bool(sd, "ready", false);
                    ds.ProfileId = ds.Ready ? JsonHelper.Int(sd, "profileId") : 0;
                    ds.Label = JsonHelper.Str(sd, "label"); ds.Provider = JsonHelper.Str(sd, "provider");
                }
                s.Slots[i] = ds;
            }
            return s;
        }

        private DeviceAccount FindAccount(int id)
        {
            foreach (DeviceAccount a in snapshot.Accounts) if (a.Id == id) return a;
            return null;
        }

        private string ProviderDisplay(string provider)
        {
            if (provider == "deepseek") return "DeepSeek";
            if (provider == "xixiapi") return "xixiapi";
            return provider ?? "";
        }

        private string BindingText(DeviceAccount a)
        {
            bool l = a.Bound.Contains(0), r = a.Bound.Contains(1);
            if (l && r) return "左+右";
            if (l) return "左卡";
            if (r) return "右卡";
            return "—";
        }

        private string StateDisplay(string state)
        {
            switch (state)
            {
                case "fresh": return "正常";
                case "fetching": return "查询中";
                case "cached": return "缓存";
                case "stale": return "缓存";
                case "auth_error": return "Key 无效";
                case "network_error": return "网络异常";
                case "protocol_error": return "响应异常";
                case "not_configured": return "未配置";
                case "idle": return "等待";
                default: return state ?? "";
            }
        }

        private Color StateColor(string state)
        {
            if (state == "fresh") return Palette.Green;
            if (state == "auth_error" || state == "protocol_error") return Palette.Red;
            if (state == "network_error") return Palette.Amber;
            if (state == "fetching") return Palette.Blue;
            return Palette.Muted;
        }

        private string BalanceText(DeviceAccount a)
        {
            if (a == null || !a.HasAmount || string.IsNullOrEmpty(a.Amount)) return "—";
            string cur = a.Currency ?? "";
            return (cur.Length > 0 ? cur + " " : "") + a.Amount;
        }

        private string StateDetailLine(DeviceAccount a)
        {
            if (a == null) return "";
            string line = StateDisplay(a.State);
            if (a.HasAmount) line += " · " + BalanceText(a) + (string.IsNullOrEmpty(a.Updated) ? "" : " · 最近成功 " + a.Updated);
            if (a.State == "auth_error") line += " · 请粘贴新的有效 Key";
            if (a.State == "fetching") line += " · 正在向官方接口查询";
            return line;
        }

        private void ApplySnapshot()
        {
            populating = true;
            try
            {
                accountsGrid.Rows.Clear();
                foreach (DeviceAccount a in snapshot.Accounts)
                {
                    int idx = accountsGrid.Rows.Add(a.Label, ProviderDisplay(a.Provider), BindingText(a), StateDisplay(a.State), BalanceText(a));
                    DataGridViewRow row = accountsGrid.Rows[idx];
                    row.Tag = a.Id;
                    row.Cells[3].Style.ForeColor = StateColor(a.State);
                    row.Cells[3].Style.Font = F(9F, FontStyle.Bold);
                    if (a.State == "auth_error") row.Cells[4].Style.ForeColor = Palette.Muted;
                }
                if (selectedId != 0)
                {
                    bool found = false;
                    foreach (DataGridViewRow row in accountsGrid.Rows)
                    {
                        if ((int)row.Tag == selectedId) { row.Selected = true; accountsGrid.CurrentCell = row.Cells[0]; found = true; break; }
                    }
                    if (!found) { selectedId = 0; addMode = true; }
                }
                if (accountsGrid.Rows.Count == 0)
                {
                    listHint.Text = "还没有 API 账号。点击右上角“＋ 新增账号”，粘贴 Key 保存后绑定到下方卡片。";
                }
                else
                {
                    listHint.Text = "共 " + snapshot.Accounts.Count + " / " + snapshot.MaxProfiles + " 个账号" + (snapshot.Busy ? " · 设备正在联网/刷新" : " · 下方下拉框可即时切换左/右卡账号");
                }

                for (int i = 0; i < 2; ++i)
                {
                    DeviceSlot sl = snapshot.Slots[i];
                    object keep = sl.ProfileId == 0 ? (object)"— 未绑定账号 —" : (object)sl.ProfileId;
                    slotCombos[i].Items.Clear();
                    ComboItem none = new ComboItem(); none.Id = 0; none.Text = "— 未绑定账号 —"; slotCombos[i].Items.Add(none);
                    int select = 0;
                    foreach (DeviceAccount a in snapshot.Accounts)
                    {
                        ComboItem ci = new ComboItem(); ci.Id = a.Id; ci.Text = a.Label + "  ·  " + ProviderDisplay(a.Provider); slotCombos[i].Items.Add(ci);
                        if (a.Id == sl.ProfileId) select = slotCombos[i].Items.Count - 1;
                    }
                    slotCombos[i].SelectedIndex = select;
                }
            }
            finally { populating = false; }
            UpdateSlotDisplay();
            UpdateEditorStatusOnly();
            UpdatePendingBindMessage();
            LayoutSlotCard(0); LayoutSlotCard(1);
        }

        private void UpdateSlotDisplay()
        {
            for (int i = 0; i < 2; ++i)
            {
                DeviceSlot sl = snapshot.Slots[i];
                DeviceAccount a = FindAccount(sl.ProfileId);
                if (sl.Ready && a != null)
                {
                    slotAliasLabels[i].Text = "当前账号：" + a.Label + "  ·  " + ProviderDisplay(a.Provider);
                    slotStateLabels[i].Text = StateDisplay(a.State);
                    slotStateLabels[i].ForeColor = StateColor(a.State);
                    string note = a.HasAmount ? "最近成功：" + BalanceText(a) + (string.IsNullOrEmpty(a.Updated) ? "" : "  ·  " + a.Updated) : "该账号尚无成功余额；绑定后会自动查询。";
                    if (a.State == "fetching") note = "正在刷新余额，请稍候…";
                    if (a.State == "auth_error") note = "Key 无效或过期：在上方选中该账号后粘贴新 Key 并保存。";
                    slotNoteLabels[i].Text = note;
                    slotRefreshBtns[i].Enabled = client.IsConnected;
                }
                else
                {
                    slotAliasLabels[i].Text = "未绑定账号";
                    slotStateLabels[i].Text = "未绑定";
                    slotStateLabels[i].ForeColor = Palette.Muted;
                    slotNoteLabels[i].Text = "在下方选择账号后自动绑定并刷新；两张卡可使用同一或不同类型的账号。";
                    slotRefreshBtns[i].Enabled = false;
                }
            }
        }

        private void UpdatePendingBindMessage()
        {
            if (pendingBindSlot < 0 || pendingBindSlot > 1) return;
            DeviceSlot sl = snapshot.Slots[pendingBindSlot];
            DeviceAccount a = FindAccount(sl.ProfileId);
            if (a == null) { pendingBindSlot = -1; return; }
            string sn = pendingBindSlot == 0 ? "左卡" : "右卡";
            if (a.State == "fresh")
            {
                ShowEditorMessage(sn + "已切到“" + a.Label + "”，刷新成功：" + BalanceText(a), false);
                pendingBindSlot = -1;
            }
            else if (a.State == "auth_error")
            {
                ShowEditorMessage(sn + "已切到“" + a.Label + "”，但 Key 无效或已过期；请选中该账号粘贴新 Key。", true);
                pendingBindSlot = -1;
            }
            else if (a.State == "network_error" || a.State == "protocol_error")
            {
                ShowEditorMessage(sn + "已切到“" + a.Label + "”，但查询失败：" + StateDisplay(a.State) + "；设备会自动重试。", true);
                pendingBindSlot = -1;
            }
            else
            {
                ShowEditorMessage(sn + "已切到“" + a.Label + "”，正在刷新余额…", false);
            }
        }

        private void UpdateEditorStatusOnly()
        {
            if (addMode || selectedId == 0)
            {
                if (addMode) editorStatus.Text = "新账号尚未保存。填写后点击“保存新账号”；保存后可到下方选择绑定左卡或右卡。";
                return;
            }
            DeviceAccount a = FindAccount(selectedId);
            if (a == null) { EnterAddMode(); return; }
            string bind = a.Bound.Count == 0 ? "未绑定（暂不查询）" : ("绑定：" + BindingText(a));
            editorStatus.Text = a.Label + "  ·  " + ProviderDisplay(a.Provider) + "\r\n" + StateDetailLine(a) + "\r\n" + bind;
        }

        private void SelectRowAccount()
        {
            if (accountsGrid.SelectedRows.Count == 0) return;
            object tag = accountsGrid.SelectedRows[0].Tag;
            if (tag == null) return;
            int id = (int)tag;
            if (id == selectedId && !addMode) return;
            OpenAccount(id, true);
        }

        private void OpenAccount(int id, bool clearKey)
        {
            DeviceAccount a = FindAccount(id);
            if (a == null) return;
            addMode = false;
            selectedId = id;
            selectedLabelOriginal = a.Label;
            providerCombo.SelectedIndex = a.Provider == "xixiapi" ? 1 : 0;
            providerCombo.Enabled = false;
            aliasBox.Text = a.Label;
            if (clearKey) { keyBox.Text = ""; showKeyCheck.Checked = false; }
            editorTitle.Text = "账号详情";
            editorSubtitle.Text = "修改别名或粘贴新 Key。已有 Key 不会从设备回读。";
            keyHint.Text = "已保存：留空不换；粘贴新 Key 可替换。";
            saveBtn.Text = "保存修改";
            deleteBtn.Visible = true;
            refreshAccountBtn.Visible = true;
            RefreshEditorLayout();
            UpdateEditorStatusOnly();
            ClearMessage();
        }

        private void RefreshEditorLayout() { LayoutEditor(); }

        private void EnterAddMode()
        {
            addMode = true;
            selectedId = 0;
            selectedLabelOriginal = "";
            populating = true;
            accountsGrid.ClearSelection();
            populating = false;
            providerCombo.Enabled = true;
            if (providerCombo.SelectedIndex < 0) providerCombo.SelectedIndex = 0;
            aliasBox.Text = "";
            keyBox.Text = "";
            showKeyCheck.Checked = false;
            editorTitle.Text = "新增账号";
            editorSubtitle.Text = "填写账号信息，Key 只在保存时经 USB 写入设备。";
            keyHint.Text = "添加时必填；编辑时留空=不换 Key。";
            saveBtn.Text = "保存新账号";
            deleteBtn.Visible = false;
            refreshAccountBtn.Visible = false;
            editorStatus.Text = "新账号尚未保存。填写后点击“保存新账号”；保存后可到下方选择绑定左卡或右卡。";
            ClearMessage();
            aliasBox.Focus();
        }

        private void ClearMessage() { editorMessage.ForeColor = Palette.Muted; editorMessage.Text = "提示：Key 不会显示回编辑框；编辑已有账号时留空即可保留原 Key。"; }
        private void ShowEditorMessage(string msg, bool error)
        {
            editorMessage.ForeColor = error ? Palette.Red : Palette.Green;
            editorMessage.Text = msg;
        }

        private void PasteKeyFromClipboard()
        {
            try
            {
                if (!Clipboard.ContainsText()) { ShowEditorMessage("剪贴板没有文本。", true); return; }
                string t = Clipboard.GetText().Trim();
                if (t.Length == 0) { ShowEditorMessage("剪贴板为空。", true); return; }
                if (t.Length >= 200 || t.Any(delegate(char c) { return c < 0x21 || c > 0x7e; }))
                {
                    ShowEditorMessage("Key 格式不符合要求：应为 1–199 个无空格的可见 ASCII 字符。", true);
                    return;
                }
                keyBox.Text = t;
                keyBox.UseSystemPasswordChar = true;
                showKeyCheck.Checked = false;
                ShowEditorMessage("已粘贴到隐藏输入框。点击“" + saveBtn.Text + "”后生效。", false);
            }
            catch (Exception ex) { ShowEditorMessage("读取剪贴板失败：" + ex.Message, true); }
        }

        private string LabelProblem(string label)
        {
            if (label.Length == 0) return null;
            if (Encoding.UTF8.GetByteCount(label) >= 24) return "别名过长：最多 23 个 UTF-8 字节（约 7 个汉字或 23 个英文字符）。";
            foreach (char ch in label)
            {
                if (ch == '\r' || ch == '\n' || ch == '\t' || ch < 0x20 || ch == 0x7f) return "别名不能包含换行、Tab 或控制字符。";
                if (ch <= 0x7e) continue;
                if (!labelChars.Contains(ch))
                {
                    return "别名中的“" + ch + "”不在设备界面字库内，会显示成方框。请改用英文/数字，或使用设备支持的汉字（如：备用、新、旧、测试、账号、余额）。";
                }
            }
            return null;
        }

        private string KeyProblem(string key)
        {
            if (string.IsNullOrEmpty(key)) return "请粘贴 API Key。";
            if (key.Length >= 200) return "Key 过长（最多 199 个字符）。";
            foreach (char ch in key) if (ch < 0x21 || ch > 0x7e) return "Key 只能包含可见 ASCII 字符，不能有空格、中文或换行。";
            return null;
        }

        private string NextDefaultLabel(string provider)
        {
            string baseName = provider == "xixiapi" ? "xixiapi " : "DeepSeek ";
            for (int n = 1; n < 100; ++n)
            {
                string cand = baseName + n.ToString(CultureInfo.InvariantCulture);
                bool used = false;
                foreach (DeviceAccount a in snapshot.Accounts) if (string.Equals(a.Label, cand, StringComparison.OrdinalIgnoreCase)) { used = true; break; }
                if (!used) return cand;
            }
            return baseName + (snapshot.Accounts.Count + 1).ToString(CultureInfo.InvariantCulture);
        }

        private async Task SaveAccountAsync()
        {
            if (!client.IsConnected) { ShowEditorMessage("设备未连接。", true); return; }
            string provider = providerCombo.SelectedIndex == 1 ? "xixiapi" : "deepseek";
            string label = aliasBox.Text.Trim();
            string key = keyBox.Text.Trim();
            string lp = LabelProblem(label);
            if (lp != null) { ShowEditorMessage(lp, true); ShowWarning(lp); aliasBox.Focus(); return; }
            if (addMode)
            {
                string kp = KeyProblem(key);
                if (kp != null) { ShowEditorMessage(kp, true); ShowWarning(kp); keyBox.Focus(); return; }
                if (label.Length == 0) label = NextDefaultLabel(provider);
                lp = LabelProblem(label);
                if (lp != null) { ShowEditorMessage(lp, true); ShowWarning(lp); return; }
                SetBusy(true, "正在保存新账号…");
                try
                {
                    Dictionary<string, object> args = new Dictionary<string, object>();
                    args["provider"] = provider; args["label"] = label; args["key"] = key;
                    Dictionary<string, object> resp = await client.RequestAsync("add", args, 3500);
                    int newId = JsonHelper.Int(resp, "id");
                    keyBox.Text = ""; showKeyCheck.Checked = false;
                    selectedId = newId; addMode = false;
                    await RefreshStateAsync(false);
                    DeviceAccount created = FindAccount(newId);
                    if (created != null) OpenAccount(newId, true);
                    ShowEditorMessage("已新增账号“" + label + "”。请在下方左/右卡下拉中选择它；绑定后自动查询余额。", false);
                }
                catch (Exception ex) { ShowEditorMessage("保存失败：" + FriendlyError(ex), true); }
                finally { SetBusy(false, ""); }
            }
            else
            {
                if (selectedId == 0) return;
                bool changeKey = key.Length > 0;
                string trimmed = label;
                if (trimmed.Length == 0) trimmed = selectedLabelOriginal;
                bool changeLabel = !string.Equals(trimmed, selectedLabelOriginal, StringComparison.Ordinal);
                if (!changeKey && !changeLabel) { ShowEditorMessage("没有任何修改。若要更换 Key，请粘贴新的 Key。", false); return; }
                lp = LabelProblem(trimmed);
                if (lp != null) { ShowEditorMessage(lp, true); ShowWarning(lp); aliasBox.Focus(); return; }
                if (changeKey)
                {
                    string kp = KeyProblem(key);
                    if (kp != null) { ShowEditorMessage(kp, true); ShowWarning(kp); keyBox.Focus(); return; }
                }
                SetBusy(true, "正在保存修改…");
                try
                {
                    Dictionary<string, object> args = new Dictionary<string, object>();
                    args["id"] = selectedId;
                    if (changeLabel) args["label"] = trimmed;
                    if (changeKey) args["key"] = key;
                    await client.RequestAsync("update", args, 3500);
                    keyBox.Text = ""; showKeyCheck.Checked = false;
                    selectedLabelOriginal = trimmed;
                    await RefreshStateAsync(false);
                    OpenAccount(selectedId, true);
                    ShowEditorMessage(changeKey ? "修改已保存，Key 已替换；设备将在绑定卡片后重新查询。" : "别名已保存。", false);
                }
                catch (Exception ex) { ShowEditorMessage("保存失败：" + FriendlyError(ex), true); }
                finally { SetBusy(false, ""); }
            }
        }

        private async Task DeleteSelectedAsync()
        {
            if (addMode || selectedId == 0 || !client.IsConnected) return;
            DeviceAccount a = FindAccount(selectedId);
            if (a == null) return;
            string msg = "确定删除账号“" + a.Label + "”吗？\r\n\r\n将移除它在该设备上的 API Key 与缓存" + (a.Bound.Count > 0 ? "，并解除当前卡片绑定" : "") + "。\r\n其他账号与 Wi-Fi 不受影响。";
            if (MessageBox.Show(this, msg, "删除账号", MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            int id = selectedId;
            SetBusy(true, "正在删除账号…");
            try
            {
                Dictionary<string, object> args = new Dictionary<string, object>(); args["id"] = id;
                await client.RequestAsync("delete", args, 3500);
                selectedId = 0; addMode = true;
                await RefreshStateAsync(false);
                EnterAddMode();
                ShowEditorMessage("账号已删除。绑定卡片已自动解除；其他账号不受影响。", false);
            }
            catch (Exception ex) { ShowEditorMessage("删除失败：" + FriendlyError(ex), true); }
            finally { SetBusy(false, ""); }
        }

        private async Task RefreshSelectedNowAsync()
        {
            if (addMode || selectedId == 0) return;
            DeviceAccount a = FindAccount(selectedId);
            if (a == null) return;
            int boundSlot = -1;
            foreach (int b in a.Bound) if (b == 0 || b == 1) { boundSlot = b; break; }
            if (boundSlot < 0) { ShowEditorMessage("该账号尚未绑定任何余额卡。请先在下方选择绑定左卡或右卡，绑定后会自动刷新。", true); return; }
            await RefreshSlotAsync(boundSlot, true);
            await Task.Delay(550);
            await RefreshStateAsync(false);
        }

        private async Task RefreshSlotAsync(int slot, bool announce)
        {
            if (!client.IsConnected) return;
            if (slot < 0 || slot > 1) { if (announce) ShowWarning("余额卡索引无效，请刷新后重试。"); return; }
            try
            {
                DeviceSlot sl = snapshot.Slots[slot];
                if (sl == null || !sl.Ready) { if (announce) ShowWarning((slot == 0 ? "左卡" : "右卡") + "尚未绑定账号。"); return; }
                Dictionary<string, object> args = new Dictionary<string, object>(); args["slot"] = slot;
                await client.RequestAsync("refresh", args, 2500);
                if (announce) ShowEditorMessage((slot == 0 ? "左卡" : "右卡") + "已请求立即刷新，结果稍后自动更新。", false);
                await Task.Delay(300);
                await RefreshStateAsync(false);
            }
            catch (Exception ex) { if (announce) ShowEditorMessage("刷新失败：" + FriendlyError(ex), true); }
        }

        private async Task OnSlotComboChangedAsync(int slot)
        {
            if (populating || connecting || !client.IsConnected) return;
            ComboItem item = slotCombos[slot].SelectedItem as ComboItem;
            if (item == null) return;
            DeviceSlot current = snapshot.Slots[slot];
            if (item.Id == current.ProfileId) return;
            populating = true;
            slotCombos[slot].Enabled = false;
            populating = false;
            Exception switchFailure = null;
            try
            {
                Dictionary<string, object> args = new Dictionary<string, object>();
                args["slot"] = slot; args["id"] = item.Id;
                await client.RequestAsync("bind", args, 3500);
                if (item.Id > 0)
                {
                    Dictionary<string, object> ra = new Dictionary<string, object>(); ra["slot"] = slot;
                    await client.RequestAsync("refresh", ra, 2500);
                }
                await RefreshStateAsync(false);
                string slotName = slot == 0 ? "左卡" : "右卡";
                if (item.Id == 0) { pendingBindSlot = -1; ShowEditorMessage(slotName + "已解除绑定；该账号若不再被其他卡使用将停止自动刷新。", false); }
                else { pendingBindSlot = slot; await RefreshStateAsync(false); }
            }
            catch (Exception ex)
            {
                switchFailure = ex;
                ShowEditorMessage("切换绑定失败：" + FriendlyError(ex), true);
            }
            finally { slotCombos[slot].Enabled = true; }
            if (switchFailure != null) await RefreshStateAsync(false);
        }

        private void SetBusy(bool busy, string message)
        {
            saveBtn.Enabled = !busy && client.IsConnected;
            deleteBtn.Enabled = !busy && client.IsConnected;
            refreshAccountBtn.Enabled = !busy && client.IsConnected && !addMode;
            aliasBox.Enabled = !busy;
            keyBox.Enabled = !busy;
            pasteKeyBtn.Enabled = !busy;
            providerCombo.Enabled = !busy && addMode;
            newAccountBtn.Enabled = !busy && client.IsConnected;
            if (busy && !string.IsNullOrEmpty(message)) { editorMessage.ForeColor = Palette.Blue; editorMessage.Text = message; }
            if (!busy) UpdateSlotButtons();
        }

        private void UpdateSlotButtons()
        {
            for (int i = 0; i < 2; ++i)
            {
                bool ready = snapshot.Slots[i].Ready && client.IsConnected;
                slotRefreshBtns[i].Enabled = ready;
                slotCombos[i].Enabled = client.IsConnected;
            }
            bool connected = client.IsConnected;
            saveBtn.Enabled = connected;
            newAccountBtn.Enabled = connected;
            deleteBtn.Enabled = connected && !addMode;
            refreshAccountBtn.Enabled = connected && !addMode;
        }

        private string FriendlyError(Exception ex)
        {
            ProtocolException pe = ex as ProtocolException;
            if (pe != null)
            {
                switch (pe.Code)
                {
                    case "bad_provider": return "账号类型无效。";
                    case "bad_label": return "别名不合法或超出长度/字符集限制。";
                    case "missing_key": return "缺少 API Key。";
                    case "bad_key_length": return "API Key 长度不符合要求。";
                    case "add_failed": return "保存失败：设备存储空间不足或 Key 格式无效。";
                    case "bad_id": return "账号编号无效或已被删除。";
                    case "update_failed": return "保存修改失败：账号不存在或写入 NVS 失败。";
                    case "delete_failed": return "删除失败：账号不存在或写入 NVS 失败。";
                    case "bind_failed": return "绑定失败：槽位无效或账号不存在。";
                    case "slot_unbound": return "该卡片尚未绑定账号。";
                    case "unknown_op": return "当前固件不支持该操作，请确认固件为 v0.7.0 或更高。";
                    case "bad_json": return "发送的命令无法被设备解析。";
                    default: return "设备返回错误：" + pe.Code;
                }
            }
            if (ex is TimeoutException) return "设备响应超时；请稍后重试，勿同时操作设备。";
            if (ex is UnauthorizedAccessException) return "串口被其他程序占用或没有访问权限。";
            if (ex is IOException) return ex.Message;
            return ex.Message;
        }

        private void ShowWarning(string msg)
        {
            MessageBox.Show(this, msg, "AIQuotaMeter 密钥管理", MessageBoxButtons.OK, MessageBoxIcon.Warning);
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            closing = true;
            pollTimer.Stop();
            try { client.Dispose(); } catch { }
            base.OnFormClosing(e);
        }
    }

    internal static class NativeMethods
    {
        [System.Runtime.InteropServices.DllImport("user32.dll")]
        public static extern bool SetProcessDPIAware();
    }

    internal static class Program
    {
        [STAThread]
        private static void Main(string[] args)
        {
            try { NativeMethods.SetProcessDPIAware(); } catch { }
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            string capturePath = "";
            string initialPort = "";
            for (int i = 0; i < args.Length; ++i)
            {
                if (args[i] == "--capture" && i + 1 < args.Length) capturePath = args[++i];
                else if (args[i] == "--port" && i + 1 < args.Length) initialPort = args[++i];
            }
            if (initialPort.Length == 0) initialPort = "";
            MainForm form = new MainForm(capturePath, initialPort);
            Application.Run(form);
        }
    }
}

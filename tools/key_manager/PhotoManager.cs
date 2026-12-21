using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace AiQuotaKeyManager
{
    internal class MonoPreviewControl : Control
    {
        private bool[] white = new bool[400 * 300];
        private Bitmap bitmap;
        private bool dragging;
        private Point lastPoint;
        public event Action<int, int> PanRequested;
        public event Action<int> ZoomRequested;
        public bool HasImage { get; private set; }

        public MonoPreviewControl()
        {
            SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
            BackColor = Color.White;
            Size = new Size(400, 300);
            Cursor = Cursors.Cross;
        }

        public void SetPixels(bool[] pixels)
        {
            if (pixels == null || pixels.Length != 400 * 300) return;
            white = pixels; HasImage = true;
            if (bitmap != null) { bitmap.Dispose(); bitmap = null; }
            bitmap = new Bitmap(400, 300, PixelFormat.Format32bppArgb);
            BitmapData bd = bitmap.LockBits(new Rectangle(0, 0, 400, 300), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
            try
            {
                int[] row = new int[400];
                for (int y = 0; y < 300; ++y)
                {
                    for (int x = 0; x < 400; ++x) row[x] = white[y * 400 + x] ? unchecked((int)0xFFFFFFFF) : unchecked((int)0xFF101010);
                    Marshal.Copy(row, 0, new IntPtr(bd.Scan0.ToInt64() + (long)y * bd.Stride), 400);
                }
            }
            finally { bitmap.UnlockBits(bd); }
            Invalidate();
        }

        public void ClearImage()
        {
            HasImage = false;
            if (bitmap != null) { bitmap.Dispose(); bitmap = null; }
            Invalidate();
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            if (HasImage && bitmap != null) { e.Graphics.DrawImageUnscaled(bitmap, 0, 0); return; }
            e.Graphics.Clear(Color.FromArgb(238, 242, 247));
            TextRenderer.DrawText(e.Graphics, "选择图片后在此预览\r\n400×300 · 1-bit 黑/白", Font, ClientRectangle, Palette.Muted, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.WordBreak);
        }

        protected override void OnMouseDown(MouseEventArgs e)
        {
            base.OnMouseDown(e);
            if (e.Button == MouseButtons.Left && HasImage) { dragging = true; lastPoint = e.Location; Capture = true; }
        }
        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            if (!dragging) return;
            int dx = e.X - lastPoint.X, dy = e.Y - lastPoint.Y;
            if (dx != 0 || dy != 0) { lastPoint = e.Location; Action<int, int> h = PanRequested; if (h != null) h(dx, dy); }
        }
        protected override void OnMouseUp(MouseEventArgs e)
        {
            base.OnMouseUp(e);
            if (dragging) { dragging = false; Capture = false; }
        }
        protected override void OnMouseWheel(MouseEventArgs e)
        {
            base.OnMouseWheel(e);
            if (!HasImage) return;
            Action<int> h = ZoomRequested; if (h != null) h(e.Delta > 0 ? 1 : -1);
        }
    }

    internal class FsEntry
    {
        public string Name = "";
        public string Path = "";
        public bool IsDir;
        public long Size;
        public long MTime;
    }

    internal static class Crc32Helper
    {
        public static uint Compute(byte[] data)
        {
            uint[] table = new uint[256];
            for (uint i = 0; i < 256; ++i)
            {
                uint c = i;
                for (int k = 0; k < 8; ++k) c = ((c & 1) != 0) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
                table[i] = c;
            }
            uint crc = 0xFFFFFFFFu;
            foreach (byte b in data) crc = table[(crc ^ b) & 0xFFu] ^ (crc >> 8);
            return ~crc;
        }
        public static uint Update(uint running, byte[] data, int offset, int count)
        {
            uint[] table = new uint[256];
            for (uint i = 0; i < 256; ++i)
            {
                uint c = i;
                for (int k = 0; k < 8; ++k) c = ((c & 1) != 0) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
                table[i] = c;
            }
            uint crc = running;
            for (int i = 0; i < count; ++i) crc = table[(crc ^ data[offset + i]) & 0xFFu] ^ (crc >> 8);
            return crc;
        }
    }

    internal class PhotoManagerForm : Form
    {
        private readonly AqmClient client;
        private readonly System.Windows.Forms.Timer statusTimer = new System.Windows.Forms.Timer();
        private string currentDir = PhotoServicePaths.FramesDir;
        private bool transferring;
        private int suppress;

        // header
        private Label connLabel;
        // editor controls
        private MonoPreviewControl preview;
        private Label infoLabel;
        private Label sourceFileLabel;
        private Button chooseBtn;
        private NumericUpDown rotationNum;
        private NumericUpDown zoomNum;
        private CheckBox autoPortraitCheck;
        private CheckBox flipHCheck;
        private CheckBox flipVCheck;
        private CheckBox autoLevelsCheck;
        private CheckBox invertCheck;
        private NumericUpDown brightnessNum;
        private NumericUpDown contrastNum;
        private NumericUpDown thresholdNum;
        private ComboBox ditherCombo;
        private TextBox uploadNameBox;
        private TextBox uploadDirBox;
        private Button uploadFrameBtn;
        private Button resetCropBtn;
        private Label previewHint;
        private Label editorStatus;
        private ProgressBar editorProgress;
        private Button rotMinusBtn;
        private Button rotPlusBtn;
        // bitmap pipeline
        private Bitmap sourceBitmap;
        private Bitmap rotatedCanvas;
        private bool[] outputWhite;
        private byte[] outputBmp;
        private string sourceFormat = "";
        private int sourceW, sourceH, exifOrientation;
        private bool sourceAlpha;
        private float canvasScale = 1f;
        private double rotationDeg;
        private double zoom = 1.0;
        private double centerU = 0.5, centerV = 0.5;
        private bool loadingImage;
        // fs controls
        private Label photoStatusLabel;
        private ComboBox intervalCombo;
        private Button applyIntervalBtn;
        private TextBox pathBox;
        private Button goBtn, upBtn, refreshFsBtn;
        private FlowLayoutPanel fsToolbar;
        private Button mkdirBtn, uploadFsBtn, downloadFsBtn, renameBtn, deleteBtn;
        private ListView fsList;
        private Label freeLabel;
        private ProgressBar fsProgress;
        private Label fsStatus;
        private List<FsEntry> currentEntries = new List<FsEntry>();
        private Panel bodyPanel;
        private CardPanel leftCard, rightCard;
        private Panel previewHost;

        private const string FramesDir = "/sdcard/ai-dash/frames";

        public PhotoManagerForm(AqmClient sharedClient)
        {
            client = sharedClient;
            BuildUi();
            Shown += async delegate { await OnShownAsync(); };
            FormClosing += delegate { if (statusTimer != null) statusTimer.Stop(); };
        }

        private Font F(float size, FontStyle style = FontStyle.Regular)
        {
            return new Font("Microsoft YaHei UI", size, style);
        }

        private void BuildUi()
        {
            Text = "AIQuotaMeter 单色相框与 SD 文件管理";
            ClientSize = new Size(1340, 900);
            MinimumSize = new Size(1200, 800);
            StartPosition = FormStartPosition.CenterParent;
            Font = F(9F);
            BackColor = Palette.Bg;
            ForeColor = Palette.Ink;
            DoubleBuffered = true;

            Panel header = new Panel();
            header.Dock = DockStyle.Top; header.Height = 64; header.BackColor = Palette.Navy;
            Controls.Add(header);
            Label title = new Label();
            title.Text = "单色相框与 SD 文件管理"; title.AutoSize = true; title.ForeColor = Color.White; title.Font = F(15F, FontStyle.Bold); title.Location = new Point(22, 10);
            header.Controls.Add(title);
            Label sub = new Label();
            sub.Text = "400×300 · 1-bit · 图片识别/任意角度旋转/裁剪/抖动预览 · 串口传输与 TF 卡任意目录管理";
            sub.AutoSize = true; sub.ForeColor = Color.FromArgb(184, 201, 224); sub.Font = F(8.5F); sub.Location = new Point(24, 40); header.Controls.Add(sub);
            connLabel = new Label();
            connLabel.AutoSize = false; connLabel.Size = new Size(220, 28); connLabel.TextAlign = ContentAlignment.MiddleRight; connLabel.Anchor = AnchorStyles.Top | AnchorStyles.Right; connLabel.Location = new Point(1100, 18); connLabel.Font = F(9F, FontStyle.Bold); connLabel.Text = "● 未连接"; connLabel.ForeColor = Color.FromArgb(255, 190, 190); header.Controls.Add(connLabel);
            header.Resize += delegate { connLabel.Left = Math.Max(500, header.ClientSize.Width - connLabel.Width - 20); };

            bodyPanel = new Panel();
            bodyPanel.Dock = DockStyle.Fill; bodyPanel.BackColor = Palette.Bg; bodyPanel.Padding = new Padding(14, 12, 14, 10);
            Controls.Add(bodyPanel);
            bodyPanel.BringToFront();

            TableLayoutPanel cols = new TableLayoutPanel();
            cols.Dock = DockStyle.Fill; cols.ColumnCount = 2; cols.RowCount = 1; cols.BackColor = Palette.Bg;
            cols.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, 570F));
            cols.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100F));
            cols.RowStyles.Add(new RowStyle(SizeType.Percent, 100F));
            bodyPanel.Controls.Add(cols);

            leftCard = new CardPanel();
            leftCard.Dock = DockStyle.Fill; leftCard.Margin = new Padding(0, 0, 8, 0);
            cols.Controls.Add(leftCard, 0, 0);
            BuildEditor(leftCard);

            rightCard = new CardPanel();
            rightCard.Dock = DockStyle.Fill; rightCard.Margin = new Padding(8, 0, 0, 0);
            cols.Controls.Add(rightCard, 1, 0);
            BuildFileManager(rightCard);
            rightCard.Resize += delegate { LayoutRight(); };

            statusTimer.Interval = 1000;
            statusTimer.Tick += delegate { UpdateConnectionLabel(); };
            statusTimer.Start();
        }

        private Label AddLabel(Control parent, string text, int x, int y, float size = 9F, Color? color = null)
        {
            Label l = new Label(); l.Text = text; l.AutoSize = true; l.Location = new Point(x, y); l.Font = F(size); l.ForeColor = color ?? Palette.Ink; parent.Controls.Add(l); return l;
        }

        private void BuildEditor(CardPanel card)
        {
            AddLabel(card, "图片编辑与单色预览", 18, 12, 11F, Palette.Ink).Font = F(11F, FontStyle.Bold);
            infoLabel = AddLabel(card, "尚未选择图片。支持 JPEG / PNG / BMP / GIF / TIFF，自动读取像素尺寸、EXIF 方向与透明通道。", 18, 38, 8.5F, Palette.Muted);
            infoLabel.AutoSize = false; infoLabel.Size = new Size(530, 36); infoLabel.AutoEllipsis = true;

            chooseBtn = PlainButton.Make("选择图片…", Palette.Blue, Color.White, 112, 32);
            chooseBtn.Location = new Point(18, 78); chooseBtn.Click += delegate { ChooseImageAsync(); }; card.Controls.Add(chooseBtn);
            sourceFileLabel = AddLabel(card, "（未选择文件）", 142, 86, 9F, Palette.Ink);
            sourceFileLabel.AutoSize = false; sourceFileLabel.Size = new Size(405, 22); sourceFileLabel.AutoEllipsis = true;

            previewHost = new Panel(); previewHost.BackColor = Color.FromArgb(211, 219, 231); previewHost.Location = new Point(65, 116); previewHost.Size = new Size(438, 324);
            card.Controls.Add(previewHost);
            preview = new MonoPreviewControl(); preview.Location = new Point(19, 12); preview.Size = new Size(400, 300); preview.Font = F(10F);
            preview.PanRequested += delegate(int dx, int dy) { PanPreview(dx, dy); };
            preview.ZoomRequested += delegate(int dir) { ZoomFromWheel(dir); };
            previewHost.Controls.Add(preview);

            previewHint = AddLabel(card, "预览区：拖动=平移裁剪 · 滚轮=缩放裁剪（4:3 裁剪框，输出固定 400×300）", 18, 446, 8F, Palette.Muted);

            AddLabel(card, "旋转°", 18, 480, 9F, Palette.Ink);
            rotationNum = new NumericUpDown(); rotationNum.Minimum = -180; rotationNum.Maximum = 180; rotationNum.DecimalPlaces = 0; rotationNum.Increment = 1; rotationNum.Value = 0; rotationNum.Location = new Point(74, 476); rotationNum.Width = 64; rotationNum.Font = F(9.5F);
            rotationNum.ValueChanged += delegate { if (suppress > 0 || loadingImage) return; rotationDeg = (double)rotationNum.Value; RebuildRotatedCanvas(); RenderPreview(); };
            card.Controls.Add(rotationNum);
            rotMinusBtn = PlainButton.Make("−90°", Palette.Soft, Palette.Ink, 48, 28); rotMinusBtn.Location = new Point(144, 476); rotMinusBtn.Click += delegate { StepRotation(-90); }; card.Controls.Add(rotMinusBtn);
            rotPlusBtn = PlainButton.Make("+90°", Palette.Soft, Palette.Ink, 48, 28); rotPlusBtn.Location = new Point(196, 476); rotPlusBtn.Click += delegate { StepRotation(90); }; card.Controls.Add(rotPlusBtn);
            autoPortraitCheck = new CheckBox(); autoPortraitCheck.Text = "竖图自动90°"; autoPortraitCheck.AutoSize = true; autoPortraitCheck.Checked = false; autoPortraitCheck.Font = F(8.5F); autoPortraitCheck.Location = new Point(252, 481); card.Controls.Add(autoPortraitCheck);
            flipHCheck = new CheckBox(); flipHCheck.Text = "水平翻转"; flipHCheck.AutoSize = true; flipHCheck.Font = F(8.5F); flipHCheck.Location = new Point(372, 481); flipHCheck.CheckedChanged += delegate { if (!loadingImage) { RebuildRotatedCanvas(); RenderPreview(); } }; card.Controls.Add(flipHCheck);
            flipVCheck = new CheckBox(); flipVCheck.Text = "垂直翻转"; flipVCheck.AutoSize = true; flipVCheck.Font = F(8.5F); flipVCheck.Location = new Point(462, 481); flipVCheck.CheckedChanged += delegate { if (!loadingImage) { RebuildRotatedCanvas(); RenderPreview(); } }; card.Controls.Add(flipVCheck);

            AddLabel(card, "裁剪缩放%", 18, 522, 9F, Palette.Ink);
            zoomNum = new NumericUpDown(); zoomNum.Minimum = 100; zoomNum.Maximum = 1200; zoomNum.DecimalPlaces = 0; zoomNum.Increment = 5; zoomNum.Value = 100; zoomNum.Location = new Point(94, 518); zoomNum.Width = 68; zoomNum.Font = F(9.5F);
            zoomNum.ValueChanged += delegate { if (suppress > 0 || loadingImage) return; zoom = (double)zoomNum.Value / 100.0; ClampCrop(); RenderPreview(); };
            card.Controls.Add(zoomNum);
            resetCropBtn = PlainButton.Make("重置裁剪", Palette.Soft, Palette.Ink, 88, 27); resetCropBtn.Location = new Point(170, 518); resetCropBtn.Click += delegate { zoom = 1.0; centerU = 0.5; centerV = 0.5; syncZoomControl(); RenderPreview(); }; card.Controls.Add(resetCropBtn);
            autoLevelsCheck = new CheckBox(); autoLevelsCheck.Text = "自动色阶"; autoLevelsCheck.AutoSize = true; autoLevelsCheck.Checked = true; autoLevelsCheck.Font = F(8.5F); autoLevelsCheck.Location = new Point(268, 523); autoLevelsCheck.CheckedChanged += delegate { if (!loadingImage) RenderPreview(); }; card.Controls.Add(autoLevelsCheck);
            invertCheck = new CheckBox(); invertCheck.Text = "反相"; invertCheck.AutoSize = true; invertCheck.Font = F(8.5F); invertCheck.Location = new Point(374, 523); invertCheck.CheckedChanged += delegate { if (!loadingImage) RenderPreview(); }; card.Controls.Add(invertCheck);
            Label ditherLabel = AddLabel(card, "算法", 414, 522, 8.5F, Palette.Ink);
            invertCheck.Location = new Point(354, 523);
            ditherCombo = new ComboBox(); ditherCombo.DropDownStyle = ComboBoxStyle.DropDownList; ditherCombo.Font = F(8.5F); ditherCombo.Items.AddRange(new object[] { "Floyd–Steinberg", "Atkinson 柔和", "有序 4×4", "阈值文字" }); ditherCombo.SelectedIndex = 0; ditherCombo.Location = new Point(448, 518); ditherCombo.Width = 110; ditherCombo.SelectedIndexChanged += delegate { if (!loadingImage) RenderPreview(); }; card.Controls.Add(ditherCombo);

            AddLabel(card, "亮度", 18, 562, 9F, Palette.Ink);
            brightnessNum = new NumericUpDown(); brightnessNum.Minimum = -100; brightnessNum.Maximum = 100; brightnessNum.Increment = 5; brightnessNum.Location = new Point(62, 558); brightnessNum.Width = 62; brightnessNum.Font = F(9F); brightnessNum.ValueChanged += delegate { if (!loadingImage) RenderPreview(); }; card.Controls.Add(brightnessNum);
            AddLabel(card, "对比度", 138, 562, 9F, Palette.Ink);
            contrastNum = new NumericUpDown(); contrastNum.Minimum = -100; contrastNum.Maximum = 100; contrastNum.Increment = 5; contrastNum.Location = new Point(192, 558); contrastNum.Width = 62; contrastNum.Font = F(9F); contrastNum.ValueChanged += delegate { if (!loadingImage) RenderPreview(); }; card.Controls.Add(contrastNum);
            AddLabel(card, "阈值", 270, 562, 9F, Palette.Ink);
            thresholdNum = new NumericUpDown(); thresholdNum.Minimum = 1; thresholdNum.Maximum = 254; thresholdNum.Value = 128; thresholdNum.Increment = 1; thresholdNum.Location = new Point(310, 558); thresholdNum.Width = 62; thresholdNum.Font = F(9F); thresholdNum.ValueChanged += delegate { if (!loadingImage) RenderPreview(); }; card.Controls.Add(thresholdNum);
            Label algHint = AddLabel(card, "步进：1° / 5 / 1", 390, 562, 8F, Palette.Muted);

            AddLabel(card, "文件名", 18, 604, 9F, Palette.Ink);
            uploadNameBox = new TextBox(); uploadNameBox.Font = F(9.5F); uploadNameBox.Location = new Point(76, 600); uploadNameBox.Width = 170; uploadNameBox.MaxLength = 100; uploadNameBox.Text = ""; card.Controls.Add(uploadNameBox);
            AddLabel(card, "设备目录", 264, 604, 9F, Palette.Ink);
            uploadDirBox = new TextBox(); uploadDirBox.Font = F(9F); uploadDirBox.Location = new Point(334, 600); uploadDirBox.Width = 218; uploadDirBox.Text = FramesDir; uploadDirBox.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right; card.Controls.Add(uploadDirBox);

            uploadFrameBtn = PlainButton.Make("上传到设备相框", Palette.Green, Color.White, 168, 36); uploadFrameBtn.Location = new Point(18, 642); uploadFrameBtn.Font = F(9.5F, FontStyle.Bold); uploadFrameBtn.Click += async delegate { await UploadFrameAsync(); }; card.Controls.Add(uploadFrameBtn);
            editorProgress = new ProgressBar(); editorProgress.Location = new Point(198, 649); editorProgress.Size = new Size(354, 22); editorProgress.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right; editorProgress.Minimum = 0; editorProgress.Maximum = 100; card.Controls.Add(editorProgress);
            editorStatus = AddLabel(card, "选择本地图片后即可预览并上传。输出：400×300 标准 1-bit BMP，约 15.6 KB。", 18, 690, 8.5F, Palette.Muted);
            editorStatus.AutoSize = false; editorStatus.Size = new Size(530, 40); editorStatus.Anchor = AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right;
            card.Resize += delegate { editorStatus.Top = Math.Max(690, card.ClientSize.Height - 50); };
            UploadPipelineIdle();
        }

        private void UploadPipelineIdle()
        {
            bool c = client.IsConnected && !transferring;
            chooseBtn.Enabled = c; rotationNum.Enabled = c && sourceBitmap != null; zoomNum.Enabled = c && sourceBitmap != null; rotMinusBtn.Enabled = c && sourceBitmap != null; rotPlusBtn.Enabled = c && sourceBitmap != null;
            autoPortraitCheck.Enabled = c; flipHCheck.Enabled = c && sourceBitmap != null; flipVCheck.Enabled = c && sourceBitmap != null; autoLevelsCheck.Enabled = c && sourceBitmap != null; invertCheck.Enabled = c && sourceBitmap != null; brightnessNum.Enabled = c && sourceBitmap != null; contrastNum.Enabled = c && sourceBitmap != null; thresholdNum.Enabled = c && sourceBitmap != null; ditherCombo.Enabled = c && sourceBitmap != null;
            uploadFrameBtn.Enabled = c && sourceBitmap != null && outputBmp != null; uploadNameBox.Enabled = c && sourceBitmap != null; uploadDirBox.Enabled = c && sourceBitmap != null; resetCropBtn.Enabled = c && sourceBitmap != null;
        }

        private void LayoutRight()
        {
            if (rightCard == null) return;
            int W = rightCard.ClientSize.Width;
            refreshFsBtn.Left = Math.Max(260, W - 16 - refreshFsBtn.Width);
            upBtn.Left = refreshFsBtn.Left - 8 - upBtn.Width;
            goBtn.Left = upBtn.Left - 8 - goBtn.Width;
            pathBox.Width = Math.Max(160, goBtn.Left - 8 - 16);
            fsList.Location = new Point(16, 178); fsList.Size = new Size(Math.Max(200, W - 32), Math.Max(120, rightCard.ClientSize.Height - 178 - 86));
            fsProgress.Location = new Point(16, Math.Max(200, rightCard.ClientSize.Height - 72)); fsProgress.Width = Math.Max(200, W - 32);
            fsStatus.Location = new Point(16, Math.Max(216, rightCard.ClientSize.Height - 42)); fsStatus.Width = Math.Max(200, W - 32);
        }

        private void BuildFileManager(CardPanel card)
        {
            AddLabel(card, "设备 SD 卡 · 任意目录与文件", 18, 12, 11F, Palette.Ink).Font = F(11F, FontStyle.Bold);
            photoStatusLabel = AddLabel(card, "相框：未读取", 18, 38, 8.5F, Palette.Muted);
            photoStatusLabel.AutoSize = false; photoStatusLabel.Size = new Size(430, 20); photoStatusLabel.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            intervalCombo = new ComboBox(); intervalCombo.DropDownStyle = ComboBoxStyle.DropDownList; intervalCombo.Font = F(9F); intervalCombo.Items.AddRange(new object[] { "关闭（仅手动）", "30 秒", "1 分钟", "5 分钟", "15 分钟", "1 小时" }); intervalCombo.SelectedIndex = 2; intervalCombo.Anchor = AnchorStyles.Top | AnchorStyles.Right; intervalCombo.Location = new Point(360, 40); intervalCombo.Width = 130; card.Controls.Add(intervalCombo);
            applyIntervalBtn = PlainButton.Make("应用轮播", Palette.Soft, Palette.Ink, 92, 28); applyIntervalBtn.Anchor = AnchorStyles.Top | AnchorStyles.Right; applyIntervalBtn.Location = new Point(500, 39); applyIntervalBtn.Click += async delegate { await ApplyIntervalAsync(); }; card.Controls.Add(applyIntervalBtn);
            card.Resize += delegate { applyIntervalBtn.Left = Math.Max(360, card.ClientSize.Width - 16 - applyIntervalBtn.Width); intervalCombo.Left = applyIntervalBtn.Left - intervalCombo.Width - 8; photoStatusLabel.Width = Math.Max(160, intervalCombo.Left - 26); };

            pathBox = new TextBox(); pathBox.Font = F(9.5F); pathBox.Text = FramesDir; pathBox.Location = new Point(16, 78); pathBox.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right; card.Controls.Add(pathBox);
            goBtn = PlainButton.Make("转到", Palette.Soft, Palette.Ink, 60, 28); goBtn.Anchor = AnchorStyles.Top | AnchorStyles.Right; goBtn.Location = new Point(600, 76); goBtn.Click += async delegate { await NavigateAsync(pathBox.Text); }; card.Controls.Add(goBtn);
            upBtn = PlainButton.Make("上一级", Palette.Soft, Palette.Ink, 78, 28); upBtn.Anchor = AnchorStyles.Top | AnchorStyles.Right; upBtn.Location = new Point(690, 76); upBtn.Click += async delegate { await NavigateParentAsync(); }; card.Controls.Add(upBtn);
            refreshFsBtn = PlainButton.Make("刷新", Palette.Soft, Palette.Ink, 60, 28); refreshFsBtn.Anchor = AnchorStyles.Top | AnchorStyles.Right; refreshFsBtn.Location = new Point(780, 76); refreshFsBtn.Click += async delegate { await RefreshFsAsync(); }; card.Controls.Add(refreshFsBtn);
            card.Resize += delegate { refreshFsBtn.Left = Math.Max(180, card.ClientSize.Width - 16 - refreshFsBtn.Width); upBtn.Left = refreshFsBtn.Left - 8 - upBtn.Width; goBtn.Left = upBtn.Left - 8 - goBtn.Width; LayoutRight(); };

            fsToolbar = new FlowLayoutPanel(); fsToolbar.Location = new Point(16, 114); fsToolbar.Height = 34; fsToolbar.Width = 700; fsToolbar.WrapContents = false; fsToolbar.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right; fsToolbar.BackColor = Color.White; card.Controls.Add(fsToolbar);
            mkdirBtn = PlainButton.Make("新建文件夹", Palette.Soft, Palette.Ink, 98, 28); mkdirBtn.Margin = new Padding(0, 0, 6, 0); mkdirBtn.Click += async delegate { await MkdirAsync(); }; fsToolbar.Controls.Add(mkdirBtn);
            uploadFsBtn = PlainButton.Make("上传文件…", Palette.Soft, Palette.Ink, 92, 28); uploadFsBtn.Margin = new Padding(0, 0, 6, 0); uploadFsBtn.Click += async delegate { await UploadArbitraryFileAsync(); }; fsToolbar.Controls.Add(uploadFsBtn);
            downloadFsBtn = PlainButton.Make("下载", Palette.Soft, Palette.Ink, 64, 28); downloadFsBtn.Margin = new Padding(0, 0, 6, 0); downloadFsBtn.Click += async delegate { await DownloadSelectedAsync(); }; fsToolbar.Controls.Add(downloadFsBtn);
            renameBtn = PlainButton.Make("重命名", Palette.Soft, Palette.Ink, 74, 28); renameBtn.Margin = new Padding(0, 0, 6, 0); renameBtn.Click += async delegate { await RenameSelectedAsync(); }; fsToolbar.Controls.Add(renameBtn);
            deleteBtn = PlainButton.Make("删除", Color.FromArgb(253, 235, 235), Palette.Red, 58, 28); deleteBtn.Margin = new Padding(0, 0, 6, 0); deleteBtn.Click += async delegate { await DeleteSelectedAsync(); }; fsToolbar.Controls.Add(deleteBtn);
            freeLabel = AddLabel(card, "SD 空间：—", 18, 153, 8.5F, Palette.Muted);

            fsList = new ListView(); fsList.View = View.Details; fsList.FullRowSelect = true; fsList.MultiSelect = false; fsList.HideSelection = false; fsList.GridLines = true; fsList.BorderStyle = BorderStyle.FixedSingle; fsList.Font = F(9F); fsList.Location = new Point(16, 178); fsList.Size = new Size(600, 420); fsList.Anchor = AnchorStyles.Top | AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right;
            fsList.Columns.Add("名称", 250, HorizontalAlignment.Left); fsList.Columns.Add("类型", 76, HorizontalAlignment.Left); fsList.Columns.Add("大小", 105, HorizontalAlignment.Right); fsList.Columns.Add("修改时间", 150, HorizontalAlignment.Left);
            fsList.SelectedIndexChanged += delegate { UpdateFsButtons(); };
            fsList.DoubleClick += async delegate { if (fsList.SelectedItems.Count > 0 && ((FsEntry)fsList.SelectedItems[0].Tag).IsDir) await NavigateAsync(((FsEntry)fsList.SelectedItems[0].Tag).Path); };
            card.Controls.Add(fsList);

            fsProgress = new ProgressBar(); fsProgress.Location = new Point(16, 660); fsProgress.Size = new Size(600, 20); fsProgress.Anchor = AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right; card.Controls.Add(fsProgress);
            fsStatus = AddLabel(card, "正在读取设备文件…", 16, 688, 8.5F, Palette.Muted); fsStatus.AutoSize = false; fsStatus.Size = new Size(600, 20); fsStatus.Anchor = AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right; fsStatus.AutoEllipsis = true;
        }

        private void UpdateConnectionLabel()
        {
            bool connected = client.IsConnected;
            connLabel.Text = connected ? "● 已连接 · 通过主窗口串口共享" : "● 未连接";
            connLabel.ForeColor = connected ? Palette.GreenLight : Color.FromArgb(255, 190, 190);
            if (!transferring)
            {
                uploadFrameBtn.Enabled = connected && sourceBitmap != null && outputBmp != null;
                bool en = connected;
                mkdirBtn.Enabled = en; uploadFsBtn.Enabled = en; refreshFsBtn.Enabled = en; goBtn.Enabled = en; upBtn.Enabled = en; applyIntervalBtn.Enabled = en; intervalCombo.Enabled = en;
                UpdateFsButtons();
                bool ed = connected && sourceBitmap != null; chooseBtn.Enabled = connected; rotationNum.Enabled = ed; zoomNum.Enabled = ed; rotMinusBtn.Enabled = ed; rotPlusBtn.Enabled = ed; flipHCheck.Enabled = ed; flipVCheck.Enabled = ed; autoLevelsCheck.Enabled = ed; invertCheck.Enabled = ed; brightnessNum.Enabled = ed; contrastNum.Enabled = ed; thresholdNum.Enabled = ed; ditherCombo.Enabled = ed; resetCropBtn.Enabled = ed; uploadNameBox.Enabled = ed; uploadDirBox.Enabled = ed;
            }
        }

        private void UpdateFsButtons()
        {
            bool connected = client.IsConnected && !transferring;
            bool selected = fsList.SelectedItems.Count > 0;
            FsEntry e = selected ? (FsEntry)fsList.SelectedItems[0].Tag : null;
            downloadFsBtn.Enabled = connected && selected && e != null && !e.IsDir;
            renameBtn.Enabled = connected && selected && e != null;
            deleteBtn.Enabled = connected && selected && e != null;
        }

        private async Task OnShownAsync()
        {
            LayoutRight();
            UpdateConnectionLabel();
            if (!client.IsConnected) return;
            await RefreshPhotoStatusAsync();
            await RefreshFsAsync();
        }

        private async Task RefreshPhotoStatusAsync()
        {
            if (!client.IsConnected) return;
            try
            {
                Dictionary<string, object> r = await client.RequestAsync("photo.status", null, 2500);
                int interval = JsonHelper.Int(r, "interval", 60);
                string cur = JsonHelper.Str(r, "current", "");
                bool active = JsonHelper.Bool(r, "active", false);
                bool paused = JsonHelper.Bool(r, "paused", false);
                int idx = 0;
                int[] vals = new int[] { 0, 30, 60, 300, 900, 3600 };
                for (int i = 0; i < vals.Length; ++i) if (vals[i] == interval) idx = i;
                intervalCombo.SelectedIndex = idx;
                photoStatusLabel.Text = "相框：" + (active ? "正在显示" : "未打开") + (active && paused ? "（已暂停）" : "") + (cur.Length > 0 ? " · " + cur : " · 暂无图片") + " · 设备相框目录 " + FramesDir;
            }
            catch (Exception ex) { photoStatusLabel.Text = "相框状态读取失败：" + FriendlyError(ex); }
        }

        private async Task ApplyIntervalAsync()
        {
            if (!client.IsConnected) return;
            int[] vals = new int[] { 0, 30, 60, 300, 900, 3600 };
            int idx = Math.Max(0, Math.Min(vals.Length - 1, intervalCombo.SelectedIndex));
            try
            {
                Dictionary<string, object> a = new Dictionary<string, object>(); a["interval"] = vals[idx];
                await client.RequestAsync("photo.config", a, 3000);
                photoStatusLabel.Text = "轮播间隔已设为“" + Convert.ToString(intervalCombo.SelectedItem) + "”（保存在设备 NVS）。";
            }
            catch (Exception ex) { fotoOperationFailed("设置轮播失败：" + FriendlyError(ex)); }
        }

        private void fotoOperationFailed(string msg) { photoStatusLabel.Text = msg; }

        private string FriendlyError(Exception ex)
        {
            ProtocolException pe = ex as ProtocolException;
            if (pe != null)
            {
                switch (pe.Code)
                {
                    case "not_mounted": return "TF 卡尚未挂载或暂时忙。";
                    case "not_found": return "文件或目录不存在。";
                    case "not_dir": return "目标不是目录。";
                    case "not_file": return "目标不是文件。";
                    case "exists": return "同名文件或目录已存在。";
                    case "no_dir": return "目标目录不存在。";
                    case "no_space": return "TF 卡剩余空间不足。";
                    case "invalid_bmp": return "不是有效的 400×300 1-bit BMP（标准调色板/头），已取消上传。";
                    case "crc_mismatch": return "整文件 CRC 校验失败，设备已清理临时文件。";
                    case "size_mismatch": return "传输长度不一致，设备已清理临时文件。" + (string.IsNullOrEmpty(pe.Detail) ? "" : "（" + pe.Detail + "）");
                    case "size_exceeded": return "发送数据超过声明长度。";
                    case "seq_mismatch": return "分块顺序不匹配，设备会话可重新上传。";
                    case "no_session": return "传输会话不存在或已超时（30 秒无操作会自动清理）。";
                    case "no_path": return "路径不合法。";
                    case "root_protected": return "不能删除或重命名 SD 卡根目录。";
                    case "too_large": return "文件超过 128 MiB 传输上限。";
                    case "io_error": return "设备 SD 卡读写失败。";
                    default: return "设备错误：" + pe.Code;
                }
            }
            if (ex is TimeoutException) return "设备响应超时。";
            if (ex is IOException) return ex.Message;
            return ex.Message;
        }

        private void RestoreEditorStatus()
        {
            editorStatus.ForeColor = Palette.Muted;
            editorStatus.Text = sourceBitmap != null ? "已载入图片；调整裁剪/旋转/算法后，点击“上传到设备相框”。" : "选择本地图片后即可预览并上传。输出：400×300 标准 1-bit BMP，约 15.6 KB。";
        }

        private void SetTransferUi(bool busy, string message)
        {
            transferring = busy;
            chooseBtn.Enabled = !busy && client.IsConnected; uploadFrameBtn.Enabled = !busy && client.IsConnected && sourceBitmap != null && outputBmp != null;
            mkdirBtn.Enabled = !busy && client.IsConnected; uploadFsBtn.Enabled = !busy && client.IsConnected; refreshFsBtn.Enabled = !busy && client.IsConnected; goBtn.Enabled = !busy && client.IsConnected; upBtn.Enabled = !busy && client.IsConnected;
            fsList.Enabled = !busy; intervalCombo.Enabled = !busy && client.IsConnected; applyIntervalBtn.Enabled = !busy && client.IsConnected;
            if (busy) { if (!string.IsNullOrEmpty(message)) { fsStatus.Text = message; editorStatus.Text = message; } }
            else { UpdateConnectionLabel(); UpdateFsButtons(); }
        }

        // ---------------- image inspection / editing ----------------

        private static ushort ReadExifOrientation(Image img)
        {
            try
            {
                foreach (PropertyItem p in img.PropertyItems)
                {
                    if (p.Id == 0x0112 && p.Value != null && p.Value.Length >= 2) return BitConverter.ToUInt16(p.Value, 0);
                }
            }
            catch { }
            return 1;
        }

        private static string FormatName(Image img)
        {
            if (img.RawFormat.Guid == ImageFormat.Jpeg.Guid) return "JPEG";
            if (img.RawFormat.Guid == ImageFormat.Png.Guid) return "PNG";
            if (img.RawFormat.Guid == ImageFormat.Bmp.Guid) return "BMP";
            if (img.RawFormat.Guid == ImageFormat.Gif.Guid) return "GIF";
            if (img.RawFormat.Guid == ImageFormat.Tiff.Guid) return "TIFF";
            return img.RawFormat.ToString();
        }

        private void ChooseImageAsync()
        {
            if (transferring) return;
            OpenFileDialog dlg = new OpenFileDialog();
            dlg.Title = "选择相框源图片";
            dlg.Filter = "常见图片|*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff|所有文件|*.*";
            if (dlg.ShowDialog(this) != DialogResult.OK) return;
            try
            {
                Cursor = Cursors.WaitCursor;
                Image img = Image.FromFile(dlg.FileName);
                try
                {
                    sourceFormat = FormatName(img); sourceW = img.Width; sourceH = img.Height; exifOrientation = ReadExifOrientation(img); sourceAlpha = Image.IsAlphaPixelFormat(img.PixelFormat);
                    Bitmap upright = new Bitmap(img.Width, img.Height, PixelFormat.Format32bppArgb);
                    using (Graphics g = Graphics.FromImage(upright))
                    {
                        g.Clear(Color.White); g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                        g.DrawImage(img, new Rectangle(0, 0, img.Width, img.Height));
                    }
                    RotateFlipType rf = RotateFlipType.RotateNoneFlipNone;
                    switch (exifOrientation)
                    {
                        case 2: rf = RotateFlipType.RotateNoneFlipX; break;
                        case 3: rf = RotateFlipType.Rotate180FlipNone; break;
                        case 4: rf = RotateFlipType.Rotate180FlipX; break;
                        case 5: rf = RotateFlipType.Rotate90FlipX; break;
                        case 6: rf = RotateFlipType.Rotate90FlipNone; break;
                        case 7: rf = RotateFlipType.Rotate270FlipX; break;
                        case 8: rf = RotateFlipType.Rotate270FlipNone; break;
                    }
                    if (rf != RotateFlipType.RotateNoneFlipNone) upright.RotateFlip(rf);
                    if (sourceBitmap != null) { sourceBitmap.Dispose(); sourceBitmap = null; }
                    if (rotatedCanvas != null) { rotatedCanvas.Dispose(); rotatedCanvas = null; }
                    loadingImage = true;
                    sourceBitmap = upright; sourceW = upright.Width; sourceH = upright.Height;
                    rotationDeg = (autoPortraitCheck.Checked && sourceH > sourceW) ? 90.0 : 0.0;
                    suppress++; rotationNum.Value = (decimal)(int)rotationDeg; suppress--;
                    flipHCheck.Checked = false; flipVCheck.Checked = false; zoom = 1.0; centerU = 0.5; centerV = 0.5;
                    brightnessNum.Value = 0; contrastNum.Value = 0; thresholdNum.Value = 128; autoLevelsCheck.Checked = true; invertCheck.Checked = false; ditherCombo.SelectedIndex = 0; syncZoomControl();
                    loadingImage = false;
                    sourceFileLabel.Text = Path.GetFileName(dlg.FileName);
                    string orientation = exifOrientation == 1 ? "1（无旋转）" : exifOrientation + "（已应用）";
                    infoLabel.Text = sourceFormat + " · 原始 " + img.Width + "×" + img.Height + " px · EXIF 方向 " + orientation + " · " + (sourceAlpha ? "含透明通道（白底合成）" : "不透明") + "\r\n处理后取景 " + sourceW + "×" + sourceH + "（竖图" + ((autoPortraitCheck.Checked && sourceH > sourceW) ? "已自动转 90°" : "未自动旋转") + "）";
                    string baseName = SanitizeFileName(Path.GetFileNameWithoutExtension(dlg.FileName));
                    uploadNameBox.Text = baseName + ".bmp";
                    uploadDirBox.Text = FramesDir;
                    RebuildRotatedCanvas(); RenderPreview();
                    editorStatus.ForeColor = Palette.Green; editorStatus.Text = "已载入图片；调整裁剪/旋转/算法后，点击“上传到设备相框”。";
                }
                finally { img.Dispose(); }
            }
            catch (Exception ex) { Cursor = Cursors.Default; editorStatus.ForeColor = Palette.Red; editorStatus.Text = "无法读取图片：" + ex.Message; MessageBox.Show(this, "无法读取所选图片：\r\n" + ex.Message, "图片格式", MessageBoxButtons.OK, MessageBoxIcon.Warning); }
            finally { Cursor = Cursors.Default; }
        }

        private string SanitizeFileName(string s)
        {
            StringBuilder sb = new StringBuilder();
            foreach (char c in s)
            {
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') sb.Append(c);
                else if (c == ' ' || c == '.') sb.Append('_');
                else if (c >= 0x4e00 && c <= 0x9fff) sb.Append(c);
            }
            string r = sb.ToString().Trim('_');
            if (r.Length == 0) r = "photo";
            if (r.Length > 60) r = r.Substring(0, 60);
            return r;
        }

        private void syncZoomControl()
        {
            suppress++;
            decimal v = (decimal)Math.Max(100, Math.Min(1200, (int)Math.Round(zoom * 100.0)));
            zoomNum.Value = v; suppress--;
        }

        private void StepRotation(double delta)
        {
            if (sourceBitmap == null) return;
            double v = rotationDeg + delta;
            while (v > 180) v -= 360; while (v < -180) v += 360;
            rotationDeg = v;
            suppress++; rotationNum.Value = (decimal)(int)Math.Round(rotationDeg); suppress--;
            RebuildRotatedCanvas(); RenderPreview();
        }

        private void RebuildRotatedCanvas()
        {
            if (sourceBitmap == null) return;
            if (rotatedCanvas != null) { rotatedCanvas.Dispose(); rotatedCanvas = null; }
            float scale = Math.Min(1f, 1200f / Math.Max(sourceBitmap.Width, sourceBitmap.Height));
            canvasScale = scale;
            float sw = sourceBitmap.Width * scale, sh = sourceBitmap.Height * scale;
            double rad = rotationDeg * Math.PI / 180.0; double cs = Math.Abs(Math.Cos(rad)), sn = Math.Abs(Math.Sin(rad));
            int cw = Math.Max(1, (int)Math.Ceiling(sw * cs + sh * sn)); int ch = Math.Max(1, (int)Math.Ceiling(sw * sn + sh * cs));
            rotatedCanvas = new Bitmap(cw, ch, PixelFormat.Format32bppArgb);
            using (Graphics g = Graphics.FromImage(rotatedCanvas))
            {
                g.Clear(Color.White); g.SmoothingMode = SmoothingMode.HighQuality; g.InterpolationMode = InterpolationMode.HighQualityBicubic; g.PixelOffsetMode = PixelOffsetMode.HighQuality; g.CompositingQuality = CompositingQuality.HighQuality;
                g.TranslateTransform(cw / 2f, ch / 2f); g.RotateTransform((float)rotationDeg);
                g.DrawImage(sourceBitmap, new RectangleF(-sw / 2f, -sh / 2f, sw, sh));
            }
            ClampCrop();
        }

        private void GetCropRect(out double x, out double y, out double w, out double h)
        {
            if (rotatedCanvas == null) { x = y = w = h = 0; return; }
            double cw = rotatedCanvas.Width, ch = rotatedCanvas.Height;
            double baseW = Math.Min(cw, ch * 4.0 / 3.0); double cropW = baseW / Math.Max(1.0, zoom); double cropH = cropW * 3.0 / 4.0;
            double cx = centerU * cw, cy = centerV * ch;
            x = cx - cropW / 2.0; y = cy - cropH / 2.0; w = cropW; h = cropH;
        }

        private void ClampCrop()
        {
            if (rotatedCanvas == null) return;
            zoom = Math.Max(1.0, Math.Min(12.0, zoom));
            double cw = rotatedCanvas.Width, ch = rotatedCanvas.Height;
            double baseW = Math.Min(cw, ch * 4.0 / 3.0); double cropW = baseW / zoom; double cropH = cropW * 3.0 / 4.0;
            double minU = (cropW / 2.0) / cw, maxU = 1.0 - minU; double minV = (cropH / 2.0) / ch, maxV = 1.0 - minV;
            if (minU > maxU) centerU = 0.5; else centerU = Math.Max(minU, Math.Min(maxU, centerU));
            if (minV > maxV) centerV = 0.5; else centerV = Math.Max(minV, Math.Min(maxV, centerV));
        }

        private void PanPreview(int dx, int dy)
        {
            if (rotatedCanvas == null) return;
            double x, y, w, h; GetCropRect(out x, out y, out w, out h);
            // Drag preview to the right -> look further left in the source.
            centerU -= (double)dx * w / 400.0 / rotatedCanvas.Width;
            centerV -= (double)dy * h / 300.0 / rotatedCanvas.Height;
            ClampCrop(); RenderPreview();
        }

        private void ZoomFromWheel(int direction)
        {
            if (rotatedCanvas == null) return;
            zoom = zoom * (direction > 0 ? 1.07 : 1.0 / 1.07);
            ClampCrop(); syncZoomControl(); RenderPreview();
        }

        private static bool[] Dither(byte[] gray, string algorithm, int threshold, bool autoLevels, int brightness, int contrast, bool invert)
        {
            const int N = 400 * 300;
            double[] v = new double[N];
            if (autoLevels)
            {
                int[] hist = new int[256]; foreach (byte b in gray) hist[b]++;
                int lo = 0, hi = 255, acc = 0, cut = (int)(N * 0.005);
                for (int i = 0; i < 256; ++i) { acc += hist[i]; if (acc >= cut) { lo = i; break; } }
                acc = 0; for (int i = 255; i >= 0; --i) { acc += hist[i]; if (acc >= cut) { hi = i; break; } }
                if (hi <= lo) { lo = 0; hi = 255; }
                for (int i = 0; i < N; ++i) v[i] = (gray[i] - lo) * 255.0 / (hi - lo);
            }
            else { for (int i = 0; i < N; ++i) v[i] = gray[i]; }
            double cf = Math.Max(0.1, (100.0 + contrast) / 100.0); double bias = brightness * 1.3;
            for (int i = 0; i < N; ++i) { double x = (v[i] / 255.0 - 0.5) * cf + 0.5 + bias / 255.0; x = Math.Max(0, Math.Min(1, x)); if (invert) x = 1 - x; v[i] = x * 255.0; }
            bool[] white = new bool[N]; double thr = Math.Max(1, Math.Min(254, threshold));
            if (algorithm == "阈值文字")
            {
                for (int i = 0; i < N; ++i) white[i] = v[i] >= thr;
                return white;
            }
            if (algorithm == "有序 4×4")
            {
                int[] bayer = new int[] { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
                double offset = 128.0 - thr;
                for (int y = 0; y < 300; ++y) for (int x = 0; x < 400; ++x) { double lim = (bayer[(y & 3) * 4 + (x & 3)] + 0.5) * 255.0 / 16.0; white[y * 400 + x] = (v[y * 400 + x] + offset) >= lim; }
                return white;
            }
            bool atkinson = algorithm == "Atkinson 柔和";
            for (int y = 0; y < 300; ++y)
            {
                for (int x = 0; x < 400; ++x)
                {
                    int i = y * 400 + x; double old = v[i]; bool w = old >= thr; white[i] = w; double err = old - (w ? 255.0 : 0.0);
                    if (atkinson)
                    {
                        double e = err / 8.0;
                        if (x + 1 < 400) v[i + 1] += e; if (x + 2 < 400) v[i + 2] += e;
                        if (y + 1 < 300) { if (x - 1 >= 0) v[i + 399] += e; v[i + 400] += e; if (x + 1 < 400) v[i + 401] += e; }
                        if (y + 2 < 300) v[i + 800] += e;
                    }
                    else
                    {
                        if (x + 1 < 400) v[i + 1] += err * 7.0 / 16.0;
                        if (y + 1 < 300) { if (x - 1 >= 0) v[i + 399] += err * 3.0 / 16.0; v[i + 400] += err * 5.0 / 16.0; if (x + 1 < 400) v[i + 401] += err * 1.0 / 16.0; }
                    }
                }
            }
            return white;
        }

        private void RenderPreview()
        {
            if (sourceBitmap == null || rotatedCanvas == null) return;
            try
            {
                double cx, cy, cw, ch; GetCropRect(out cx, out cy, out cw, out ch);
                using (Bitmap crop = new Bitmap(400, 300, PixelFormat.Format32bppArgb))
                {
                    using (Graphics g = Graphics.FromImage(crop))
                    {
                        g.Clear(Color.White); g.InterpolationMode = InterpolationMode.HighQualityBicubic; g.PixelOffsetMode = PixelOffsetMode.HighQuality; g.CompositingQuality = CompositingQuality.HighQuality;
                        g.DrawImage(rotatedCanvas, new RectangleF(0, 0, 400, 300), new RectangleF((float)cx, (float)cy, (float)cw, (float)ch), GraphicsUnit.Pixel);
                    }
                    byte[] gray = new byte[400 * 300];
                    BitmapData bd = crop.LockBits(new Rectangle(0, 0, 400, 300), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
                    try
                    {
                        int[] line = new int[400];
                        for (int y = 0; y < 300; ++y)
                        {
                            Marshal.Copy(new IntPtr(bd.Scan0.ToInt64() + (long)y * bd.Stride), line, 0, 400);
                            for (int x = 0; x < 400; ++x)
                            {
                                int p = line[x]; int r = (p >> 16) & 255, gg = (p >> 8) & 255, b = p & 255;
                                gray[y * 400 + x] = (byte)((299 * r + 587 * gg + 114 * b) / 1000);
                            }
                        }
                    }
                    finally { crop.UnlockBits(bd); }
                    string alg = ditherCombo.SelectedItem as string ?? "Floyd–Steinberg";
                    outputWhite = Dither(gray, alg, (int)thresholdNum.Value, autoLevelsCheck.Checked, (int)brightnessNum.Value, (int)contrastNum.Value, invertCheck.Checked);
                    preview.SetPixels(outputWhite);
                    outputBmp = BuildBmp(outputWhite);
                    uploadFrameBtn.Enabled = !transferring && client.IsConnected;
                }
            }
            catch (Exception ex) { editorStatus.ForeColor = Palette.Red; editorStatus.Text = "预览失败：" + ex.Message; }
        }

        private static void WriteU16(byte[] b, int off, int v) { b[off] = (byte)(v & 255); b[off + 1] = (byte)((v >> 8) & 255); }
        private static void WriteU32(byte[] b, int off, long v) { b[off] = (byte)(v & 255); b[off + 1] = (byte)((v >> 8) & 255); b[off + 2] = (byte)((v >> 16) & 255); b[off + 3] = (byte)((v >> 24) & 255); }

        private static byte[] BuildBmp(bool[] white)
        {
            byte[] b = new byte[62 + 52 * 300];
            b[0] = (byte)'B'; b[1] = (byte)'M'; WriteU32(b, 2, b.Length); WriteU32(b, 10, 62); WriteU32(b, 14, 40); WriteU32(b, 18, 400); WriteU32(b, 22, 300); WriteU16(b, 26, 1); WriteU16(b, 28, 1); WriteU32(b, 30, 0); WriteU32(b, 34, 52 * 300); WriteU32(b, 38, 2835); WriteU32(b, 42, 2835); WriteU32(b, 46, 2); WriteU32(b, 50, 2);
            b[58] = 255; b[59] = 255; b[60] = 255; b[61] = 0;
            for (int y = 0; y < 300; ++y)
            {
                int srcY = 299 - y; int off = 62 + y * 52;
                for (int xb = 0; xb < 50; ++xb)
                {
                    byte bits = 0;
                    for (int bit = 0; bit < 8; ++bit) if (white[srcY * 400 + xb * 8 + bit]) bits |= (byte)(0x80 >> bit);
                    b[off + xb] = bits;
                }
            }
            return b;
        }

        private bool ByteArraysEqual(byte[] a, byte[] b) { if (a == null || b == null || a.Length != b.Length) return false; for (int i = 0; i < a.Length; ++i) if (a[i] != b[i]) return false; return true; }

        private async Task UploadFrameAsync()
        {
            if (transferring || sourceBitmap == null || outputBmp == null) return;
            if (!client.IsConnected) { editorStatus.ForeColor = Palette.Red; editorStatus.Text = "设备未连接。"; return; }
            string dir = uploadDirBox.Text.Trim();
            string name = uploadNameBox.Text.Trim();
            if (name.Length == 0) { MessageBox.Show(this, "请输入上传文件名。", "上传", MessageBoxButtons.OK, MessageBoxIcon.Warning); return; }
            if (name.IndexOf('/') >= 0 || name.IndexOf('\\') >= 0 || name == "." || name == "..") { MessageBox.Show(this, "文件名不能包含路径分隔符。", "上传", MessageBoxButtons.OK, MessageBoxIcon.Warning); return; }
            if (!name.EndsWith(".bmp", StringComparison.OrdinalIgnoreCase)) name += ".bmp";
            if (!dir.StartsWith("/sdcard", StringComparison.Ordinal) || dir.Length == 0) { MessageBox.Show(this, "设备目录需以 /sdcard 开头。", "上传", MessageBoxButtons.OK, MessageBoxIcon.Warning); return; }
            string remote = (dir == "/sdcard" ? "/sdcard/" : dir.TrimEnd('/') + "/") + name;
            SetTransferUi(true, "正在上传相框图片：0%");
            Exception failure = null; bool success = false;
            try
            {
                await UploadBytesCoreAsync(outputBmp, remote, true, delegate(int pct) { editorProgress.Value = Math.Max(0, Math.Min(100, pct)); editorStatus.ForeColor = Palette.Blue; editorStatus.Text = "正在上传相框图片：" + pct + "%"; });
                success = true;
            }
            catch (Exception ex) { failure = ex; }
            SetTransferUi(false, "");
            if (success)
            {
                editorProgress.Value = 100; editorStatus.ForeColor = Palette.Green; editorStatus.Text = "上传成功：" + remote + "（" + outputBmp.Length + " B，CRC 校验通过）";
                uploadDirBox.Text = dir; await RefreshPhotoStatusAsync();
                if (currentDir == dir) await RefreshFsAsync();
            }
            else { editorProgress.Value = 0; editorStatus.ForeColor = Palette.Red; editorStatus.Text = "上传失败：" + FriendlyError(failure); }
        }

        private async Task UploadBytesCoreAsync(byte[] data, string remotePath, bool overwrite, Action<int> progress)
        {
            uint crc = Crc32Helper.Compute(data);
            Dictionary<string, object> begin = new Dictionary<string, object>(); begin["path"] = remotePath; begin["size"] = (long)data.Length; begin["crc"] = (long)crc; begin["overwrite"] = overwrite;
            Dictionary<string, object> r = await client.RequestAsync("fs.put.begin", begin, 4000);
            long sid = JsonHelper.Long(r, "sid", 0); if (sid == 0) throw new IOException("设备未返回上传会话号");
            int chunk = (int)JsonHelper.Long(r, "chunk", 384); if (chunk <= 0 || chunk > 384) chunk = 384;
            int totalChunks = (data.Length + chunk - 1) / chunk;
            Exception failure = null;
            try
            {
                for (int seq = 0; seq < totalChunks; ++seq)
                {
                    int off = seq * chunk; int n = Math.Min(chunk, data.Length - off);
                    byte[] part = new byte[n]; Array.Copy(data, off, part, 0, n);
                    Dictionary<string, object> ca = new Dictionary<string, object>(); ca["sid"] = sid; ca["seq"] = seq; ca["data"] = Convert.ToBase64String(part);
                    bool acked = false; Exception lastEx = null;
                    for (int attempt = 0; attempt < 3 && !acked; ++attempt)
                    {
                        try { await client.RequestAsync("fs.put.chunk", ca, 4500); acked = true; }
                        catch (TimeoutException ex) { lastEx = ex; }
                    }
                    if (!acked) throw lastEx ?? new TimeoutException("分块确认超时");
                    if (progress != null) progress(data.Length == 0 ? 99 : (int)((seq + 1) * 96L / totalChunks));
                }
                Dictionary<string, object> end = new Dictionary<string, object>(); end["sid"] = sid;
                await client.RequestAsync("fs.put.end", end, 6000);
                if (progress != null) progress(100);
            }
            catch (Exception ex) { failure = ex; }
            if (failure != null)
            {
                try { Dictionary<string, object> abort = new Dictionary<string, object>(); abort["sid"] = sid; await client.RequestAsync("fs.put.abort", abort, 1500); } catch { }
                throw failure;
            }
        }

        // ---------------- file manager ----------------

        private static string FmtSize(long bytes)
        {
            if (bytes < 1024) return bytes + " B";
            if (bytes < 1024 * 1024) return (bytes / 1024.0).ToString("0.0", CultureInfo.InvariantCulture) + " KB";
            if (bytes < 1024L * 1024 * 1024) return (bytes / 1048576.0).ToString("0.00", CultureInfo.InvariantCulture) + " MB";
            return (bytes / 1073741824.0).ToString("0.00", CultureInfo.InvariantCulture) + " GB";
        }

        private string ParentOf(string path)
        {
            if (path == "/sdcard") return "/sdcard";
            int idx = path.LastIndexOf('/');
            if (idx <= 0) return "/sdcard";
            string p = path.Substring(0, idx);
            return p.Length < 7 ? "/sdcard" : p;
        }

        private async Task RefreshFsAsync()
        {
            if (!client.IsConnected || transferring) return;
            fsStatus.ForeColor = Palette.Blue; fsStatus.Text = "正在读取目录 " + currentDir + " …";
            try
            {
                List<FsEntry> all = new List<FsEntry>(); int offset = 0; int guard = 0;
                while (guard++ < 200)
                {
                    Dictionary<string, object> a = new Dictionary<string, object>(); a["path"] = currentDir; a["offset"] = offset;
                    Dictionary<string, object> r = await client.RequestAsync("fs.list", a, 4000);
                    foreach (object o in JsonHelper.Array(r, "entries"))
                    {
                        Dictionary<string, object> d = JsonHelper.Dict(o); if (d == null) continue;
                        FsEntry e = new FsEntry(); e.Name = JsonHelper.Str(d, "name"); e.Path = JsonHelper.Str(d, "path"); e.IsDir = JsonHelper.Bool(d, "dir", false); e.Size = JsonHelper.Long(d, "size", 0); e.MTime = JsonHelper.Long(d, "mtime", 0); all.Add(e);
                    }
                    offset = JsonHelper.Int(r, "nextOffset", -1); if (offset < 0) break;
                }
                all = all.OrderBy(delegate(FsEntry e) { return e.IsDir ? 0 : 1; }).ThenBy(delegate(FsEntry e) { return e.Name; }, StringComparer.OrdinalIgnoreCase).ToList();
                currentEntries = all;
                fsList.BeginUpdate();
                fsList.Items.Clear();
                fsList.Groups.Clear();
                foreach (FsEntry e in all)
                {
                    ListViewItem it = new ListViewItem(e.Name); it.Tag = e; it.SubItems.Add(e.IsDir ? "文件夹" : Path.GetExtension(e.Name).TrimStart('.').ToUpperInvariant() + " 文件"); it.SubItems.Add(e.IsDir ? "—" : FmtSize(e.Size));
                    DateTime dt = new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc).AddSeconds(e.MTime).ToLocalTime(); it.SubItems.Add(e.MTime > 0 ? dt.ToString("yyyy-MM-dd HH:mm") : "—");
                    fsList.Items.Add(it);
                }
                fsList.EndUpdate();
                pathBox.Text = currentDir; freeLabel.Text = "SD 空间：—";
                fsStatus.ForeColor = Palette.Muted; fsStatus.Text = "共 " + all.Count + " 项（目录优先，按名称排序）。双击文件夹进入；日志与相框都可在此管理。";
                UpdateFsButtons();
                await RefreshFreeAsync();
            }
            catch (Exception ex) { fsStatus.ForeColor = Palette.Red; fsStatus.Text = "读取目录失败：" + FriendlyError(ex); }
        }

        private async Task RefreshFreeAsync()
        {
            try { Dictionary<string, object> r = await client.RequestAsync("fs.free", null, 2500); long total = JsonHelper.Long(r, "total", 0), free = JsonHelper.Long(r, "free", 0); freeLabel.Text = "SD 空间：剩余 " + FmtSize(free) + " / 总 " + FmtSize(total); }
            catch (Exception ex) { freeLabel.Text = "SD 空间：读取失败（" + FriendlyError(ex) + "）"; }
        }

        private async Task NavigateAsync(string path)
        {
            if (transferring) return;
            string p = (path ?? "").Trim();
            if (p.Length == 0) p = "/sdcard";
            currentDir = p;
            await RefreshFsAsync();
        }
        private async Task NavigateParentAsync() { if (transferring) return; currentDir = ParentOf(currentDir); await RefreshFsAsync(); }

        private string Prompt(string title, string label, string initial)
        {
            using (Form f = new Form())
            {
                f.Text = title; f.FormBorderStyle = FormBorderStyle.FixedDialog; f.StartPosition = FormStartPosition.CenterParent; f.MinimizeBox = false; f.MaximizeBox = false; f.ClientSize = new Size(390, 140); f.BackColor = Palette.Bg; f.Font = F(9F);
                Label l = new Label(); l.Text = label; l.AutoSize = true; l.Location = new Point(18, 18); f.Controls.Add(l);
                TextBox t = new TextBox(); t.Text = initial ?? ""; t.Location = new Point(18, 46); t.Width = 354; t.Font = F(10F); f.Controls.Add(t);
                Button ok = PlainButton.Make("确定", Palette.Blue, Color.White, 84, 30); ok.Location = new Point(198, 92); ok.DialogResult = DialogResult.OK; f.Controls.Add(ok);
                Button cancel = PlainButton.Make("取消", Palette.Soft, Palette.Ink, 84, 30); cancel.Location = new Point(288, 92); cancel.DialogResult = DialogResult.Cancel; f.Controls.Add(cancel);
                f.AcceptButton = ok; f.CancelButton = cancel;
                if (f.ShowDialog(this) != DialogResult.OK) return null;
                return t.Text.Trim();
            }
        }

        private static bool ValidLeafName(string name)
        {
            if (string.IsNullOrEmpty(name) || name == "." || name == "..") return false;
            if (name.IndexOf('/') >= 0 || name.IndexOf('\\') >= 0) return false;
            foreach (char c in name) if (c < 0x20 || c == 0x7f) return false;
            return true;
        }

        private async Task MkdirAsync()
        {
            if (!client.IsConnected || transferring) return;
            string name = Prompt("新建文件夹", "文件夹名称：", "new-folder");
            if (name == null) return;
            if (!ValidLeafName(name)) { MessageBox.Show(this, "名称不能为空，且不能含 / \\ 或控制字符。", "新建文件夹", MessageBoxButtons.OK, MessageBoxIcon.Warning); return; }
            string remote = (currentDir == "/sdcard" ? "/sdcard/" : currentDir.TrimEnd('/') + "/") + name;
            try { Dictionary<string, object> a = new Dictionary<string, object>(); a["path"] = remote; await client.RequestAsync("fs.mkdir", a, 3500); fsStatus.Text = "已创建文件夹 " + remote; await RefreshFsAsync(); }
            catch (Exception ex) { fsStatus.ForeColor = Palette.Red; fsStatus.Text = "新建文件夹失败：" + FriendlyError(ex); }
        }

        private async Task UploadArbitraryFileAsync()
        {
            if (!client.IsConnected || transferring) return;
            OpenFileDialog dlg = new OpenFileDialog(); dlg.Title = "上传文件到 " + currentDir; dlg.Filter = "所有文件|*.*";
            if (dlg.ShowDialog(this) != DialogResult.OK) return;
            byte[] data;
            try
            {
                FileInfo fi = new FileInfo(dlg.FileName); if (fi.Length > 128L * 1024 * 1024) { MessageBox.Show(this, "单个文件最大支持 128 MiB。", "上传文件", MessageBoxButtons.OK, MessageBoxIcon.Warning); return; }
                data = File.ReadAllBytes(dlg.FileName);
            }
            catch (Exception ex) { MessageBox.Show(this, "读取本地文件失败：" + ex.Message, "上传文件", MessageBoxButtons.OK, MessageBoxIcon.Warning); return; }
            string name = Path.GetFileName(dlg.FileName);
            if (!ValidLeafName(name)) { MessageBox.Show(this, "文件名不合法。", "上传文件", MessageBoxButtons.OK, MessageBoxIcon.Warning); return; }
            string remote = (currentDir == "/sdcard" ? "/sdcard/" : currentDir.TrimEnd('/') + "/") + name;
            bool exists = currentEntries.Any(delegate(FsEntry e) { return string.Equals(e.Name, name, StringComparison.OrdinalIgnoreCase); });
            if (exists && MessageBox.Show(this, "当前目录已存在“" + name + "”，是否覆盖？\r\n" + remote, "确认覆盖", MessageBoxButtons.YesNo, MessageBoxIcon.Warning) != DialogResult.Yes) return;
            SetTransferUi(true, "正在上传 " + name + " …");
            Exception failure = null; bool success = false;
            try { await UploadBytesCoreAsync(data, remote, exists, delegate(int pct) { fsProgress.Value = Math.Max(0, Math.Min(100, pct)); fsStatus.ForeColor = Palette.Blue; fsStatus.Text = "正在上传 " + name + "：" + pct + "%"; }); success = true; }
            catch (Exception ex) { failure = ex; }
            SetTransferUi(false, ""); RestoreEditorStatus();
            if (success) { fsProgress.Value = 100; await RefreshFsAsync(); fsStatus.ForeColor = Palette.Green; fsStatus.Text = "上传成功：" + remote + "（CRC 校验通过）"; if (currentDir == FramesDir) await RefreshPhotoStatusAsync(); }
            else { fsProgress.Value = 0; fsStatus.ForeColor = Palette.Red; fsStatus.Text = "上传失败：" + FriendlyError(failure); }
        }

        private async Task DownloadSelectedAsync()
        {
            if (!client.IsConnected || transferring || fsList.SelectedItems.Count == 0) return;
            FsEntry e = (FsEntry)fsList.SelectedItems[0].Tag; if (e.IsDir) return;
            SaveFileDialog dlg = new SaveFileDialog(); dlg.Title = "保存设备文件"; dlg.FileName = e.Name; dlg.Filter = "所有文件|*.*"; if (dlg.ShowDialog(this) != DialogResult.OK) return;
            SetTransferUi(true, "正在下载 " + e.Name + " …");
            Exception failure = null; bool success = false; long sid = 0; byte[] result = null;
            try
            {
                Dictionary<string, object> a = new Dictionary<string, object>(); a["path"] = e.Path;
                Dictionary<string, object> begin = await client.RequestAsync("fs.get.begin", a, 3500); sid = JsonHelper.Long(begin, "sid", 0); long size = JsonHelper.Long(begin, "size", 0); int chunk = (int)JsonHelper.Long(begin, "chunk", 384); if (chunk <= 0 || chunk > 384) chunk = 384;
                MemoryStream ms = new MemoryStream(); long offset = 0; int guard = 0;
                while (offset < size && guard++ < 1000000)
                {
                    Dictionary<string, object> ca = new Dictionary<string, object>(); ca["sid"] = sid; ca["offset"] = offset;
                    Dictionary<string, object> r = null; Exception lastEx = null; bool got = false;
                    for (int attempt = 0; attempt < 3 && !got; ++attempt) { try { r = await client.RequestAsync("fs.get.chunk", ca, 4500); got = true; } catch (TimeoutException ex) { lastEx = ex; } }
                    if (!got) throw lastEx ?? new TimeoutException("下载分块超时");
                    byte[] part = Convert.FromBase64String(JsonHelper.Str(r, "data", "")); long next = JsonHelper.Long(r, "next", offset + part.Length); long crc = JsonHelper.Long(r, "crc", 0);
                    uint actual = Crc32Helper.Update(0xFFFFFFFFu, part, 0, part.Length); actual = ~actual;
                    if ((long)actual != crc) throw new IOException("下载分块 CRC 不一致");
                    if (next <= offset && offset < size) throw new IOException("下载偏移未推进"); ms.Write(part, 0, part.Length); offset = next;
                    fsProgress.Value = size > 0 ? (int)(offset * 100L / size) : 100; fsStatus.ForeColor = Palette.Blue; fsStatus.Text = "正在下载 " + e.Name + "：" + fsProgress.Value + "%";
                }
                if (offset != size) throw new IOException("下载长度不完整");
                try { if (sid != 0) { Dictionary<string, object> end = new Dictionary<string, object>(); end["sid"] = sid; await client.RequestAsync("fs.get.end", end, 2000); } } catch { }
                result = ms.ToArray(); File.WriteAllBytes(dlg.FileName, result); success = true;
            }
            catch (Exception ex) { failure = ex; }
            if (!success && sid != 0) { try { Dictionary<string, object> end = new Dictionary<string, object>(); end["sid"] = sid; await client.RequestAsync("fs.get.end", end, 1500); } catch { } }
            SetTransferUi(false, ""); RestoreEditorStatus();
            if (success) { fsProgress.Value = 100; fsStatus.ForeColor = Palette.Green; fsStatus.Text = "已下载 " + e.Name + " 到 " + dlg.FileName + "（" + result.Length + " B，分块 CRC 校验通过）"; }
            else { fsProgress.Value = 0; fsStatus.ForeColor = Palette.Red; fsStatus.Text = "下载失败：" + FriendlyError(failure); }
        }

        private async Task RenameSelectedAsync()
        {
            if (!client.IsConnected || transferring || fsList.SelectedItems.Count == 0) return;
            FsEntry e = (FsEntry)fsList.SelectedItems[0].Tag;
            string name = Prompt("重命名", "新名称：", e.Name); if (name == null) return;
            if (!ValidLeafName(name) || name == e.Name) return;
            string remote = (currentDir == "/sdcard" ? "/sdcard/" : currentDir.TrimEnd('/') + "/") + name;
            try { Dictionary<string, object> a = new Dictionary<string, object>(); a["from"] = e.Path; a["to"] = remote; await client.RequestAsync("fs.rename", a, 3500); await RefreshFsAsync(); fsStatus.ForeColor = Palette.Green; fsStatus.Text = "已重命名为 " + name; }
            catch (Exception ex) { fsStatus.ForeColor = Palette.Red; fsStatus.Text = "重命名失败：" + FriendlyError(ex); }
        }

        private async Task DeleteSelectedAsync()
        {
            if (!client.IsConnected || transferring || fsList.SelectedItems.Count == 0) return;
            FsEntry e = (FsEntry)fsList.SelectedItems[0].Tag;
            string msg = "确定删除 " + e.Path + " 吗？\r\n" + (e.IsDir ? "这是文件夹，将递归删除其中所有文件和子目录。" : "文件将被永久删除。");
            if (MessageBox.Show(this, msg, "确认删除", MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            try
            {
                Dictionary<string, object> a = new Dictionary<string, object>(); a["path"] = e.Path;
                await client.RequestAsync("fs.remove", a, 8000); await RefreshFsAsync(); fsStatus.ForeColor = Palette.Green; fsStatus.Text = "已删除 " + e.Name;
                if (currentDir == FramesDir) await RefreshPhotoStatusAsync();
            }
            catch (Exception ex) { fsStatus.ForeColor = Palette.Red; fsStatus.Text = "删除失败：" + FriendlyError(ex); }
        }
    }

    internal static class PhotoServicePaths
    {
        public const string FramesDir = "/sdcard/ai-dash/frames";
    }
}

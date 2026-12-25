// The PC side with a window: installs the app and, if the user wants that, registers it to connect by itself, with the instructions next to each button.
// Built by ../build_pc.py with the C# 5 compiler that comes with Windows; nothing has to be installed to run it.
#pragma warning disable 162, 429  // what only the other of the two (Which.Beta) does
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Linq;
using System.Net;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Windows.Forms;

[assembly: AssemblyTitle("프레임 보간 설치 도구 / Frame Interpolation Installer")]
// AssemblyVersion comes from the app's manifest (build_pc.py): written by hand here it stayed behind, and the tool then always offered a "newer" one.

static class Look
{
    public static readonly Color Back = Color.FromArgb(0xEE, 0xF3, 0xF2), Card = Color.White, Text = Color.FromArgb(0x17, 0x25, 0x22), Dim = Color.FromArgb(0x52, 0x65, 0x61),
        Accent = Color.FromArgb(0x0B, 0x6E, 0x65), Line = Color.FromArgb(0xD3, 0xDE, 0xDB), Warn = Color.FromArgb(0x9A, 0x4A, 0x00);
    public static Font Font(float size, bool bold)
    {
        return new Font("맑은 고딕", size, bold ? FontStyle.Bold : FontStyle.Regular);
    }
}

/// One numbered step: what to do, how it stands, and at most one button.
class Step : TableLayoutPanel
{
    readonly Label title, about, state;
    public readonly Button Button;
    readonly string number;
    bool done;

    public Step(string number, string name, string text, string button)
    {
        this.number = number;
        BackColor = Look.Card;
        ColumnCount = 3;
        RowCount = 3;
        AutoSize = true;
        Dock = DockStyle.Top;
        Padding = new Padding(16, 14, 16, 14);
        Margin = new Padding(0, 0, 0, 10);
        ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, 48));
        ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        title = Line(name, 11.5f, true, Look.Text);
        about = Line(text, 9.5f, false, Look.Dim);
        state = Line("", 9.5f, true, Look.Dim);
        Controls.Add(title, 1, 0);
        Controls.Add(about, 1, 1);
        Controls.Add(state, 1, 2);
        if (button != null)
        {
            Button = new Button { Text = button, AutoSize = true, MinimumSize = new Size(128, 38), Font = Look.Font(10, true), FlatStyle = FlatStyle.Flat, Anchor = AnchorStyles.Right, Margin = new Padding(16, 0, 0, 0), AccessibleName = name + ": " + button };
            Button.FlatAppearance.BorderColor = Look.Accent;
            Button.TextChanged += delegate { Button.AccessibleName = name + ": " + Button.Text; };
            Controls.Add(Button, 2, 0);
            SetRowSpan(Button, 3);
            Primary(false);
        }
    }

    static Label Line(string s, float size, bool bold, Color c)
    {
        return new Label { Text = s, Font = Look.Font(size, bold), ForeColor = c, AutoSize = true, Margin = new Padding(0, 1, 0, 3), Anchor = AnchorStyles.Left | AnchorStyles.Right };
    }

    public void Primary(bool on)
    {
        if (Button == null) return;
        Button.BackColor = on ? Look.Accent : Look.Card;
        Button.ForeColor = on ? Color.White : Look.Accent;
    }

    public void Show(string s, bool ok, bool warn)
    {
        if (state.Text != s) state.Text = s;
        state.ForeColor = ok ? Look.Accent : warn ? Look.Warn : Look.Dim;
        if (done == ok) return;
        done = ok;
        Invalidate();
    }

    public string About
    {
        set { if (about.Text != value) about.Text = value; }
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        var g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        using (var p = new Pen(Look.Line)) g.DrawRectangle(p, 0, 0, Width - 1, Height - 1);
        var d = title.Height + 4;
        var r = new Rectangle(Padding.Left, Padding.Top, d, d);
        using (var b = new SolidBrush(done ? Look.Accent : Look.Back)) g.FillEllipse(b, r);
        TextRenderer.DrawText(g, done ? "✓" : number, Look.Font(10.5f, true), r, done ? Color.White : Look.Dim, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
    }
}

class Device
{
    public string Serial, Hardware, Model, Release;
    public int Sdk, Version;
    public bool Registered, Running;
    public override string ToString()
    {
        return Model + " (" + Serial + ")";
    }
}

class SetupWindow : Form
{
    // the beta is an app of its own (Which.java)
    const string Code = "local.fg.control", Package = Which.Beta ? Code + ".beta" : Code, Log = Which.Beta ? "/data/local/tmp/fg_control_beta.log" : "/data/local/tmp/fg_control.log", Helper = Which.Beta ? "fg_beta_broker" : "fg_broker",
        Mark = Which.Beta ? "/data/local/tmp/fg_beta_" : "/data/local/tmp/fg_", Done = Mark + "enrolled", Refused = Mark + "refused", Files = "/sdcard/Android/data/" + Package + "/files", Token = Files + "/enroll-token", Result = Files + "/enroll-result";
    static readonly string Here = AppDomain.CurrentDomain.BaseDirectory;
    readonly string adb = FindAdb();
    readonly int version = int.Parse(Encoding.ASCII.GetString(Resource("version")));
    readonly Step connect, install, auto, use;
    readonly ComboBox devices = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Font = Look.Font(10, false), Width = 320, Visible = false, AccessibleName = T("기기", "Device") };
    readonly Label result = new Label { AutoSize = true, Font = Look.Font(10, true), Margin = new Padding(2, 4, 0, 8), ForeColor = Look.Accent };
    readonly TextBox log = new TextBox { Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, Dock = DockStyle.Top, Height = 130, Visible = false, BackColor = Color.White, Font = new Font("Consolas", 9), AccessibleName = T("자세한 기록", "Detailed log") };
    readonly FlowLayoutPanel links = new FlowLayoutPanel { AutoSize = true, Dock = DockStyle.Top };
    readonly LinkLabel again;
    // Korean on a Korean Windows, English everywhere else. The log to pass on stays Korean.
    static string T(string korean, string english)
    {
        return System.Globalization.CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "ko" ? korean : english;
    }

    static readonly string Ask = T("기기 화면을 보세요. 허용 창이 뜨면 '항상 허용'을 체크하고 허용을 누르세요.", "Look at the device. When a window asks, tick 'Always allow' and allow it.");
    Device current;
    bool busy, probing;

    [STAThread]
    static void Main(string[] a)
    {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        var m = new SetupWindow();
        // --shot <file>: a picture of the window for the manual
        if (a.Length == 2 && a[0] == "--shot")
        {
            var t = new Timer { Interval = 7000, Enabled = true };
            t.Tick += delegate
            {
                using (var b = new Bitmap(m.Width, m.Height))
                {
                    m.DrawToBitmap(b, new Rectangle(0, 0, m.Width, m.Height));
                    b.Save(a[1]);
                }
                Application.Exit();
            };
        }
        Application.Run(m);
    }

    SetupWindow()
    {
        Text = Which.Beta ? T("프레임 보간 베타 설치 도구", "Frame Interpolation Beta Installer") : T("프레임 보간 설치 도구", "Frame Interpolation Installer");
        Font = Look.Font(9.5f, false);
        BackColor = Look.Back;
        AutoScaleDimensions = new SizeF(96, 96);
        AutoScaleMode = AutoScaleMode.Dpi;
        ClientSize = new Size(820, 800);
        Load += delegate
        {
            var area = Screen.FromControl(this).WorkingArea;
            if (Height > area.Height) SetBounds(Left, area.Top, Width, area.Height);
        };
        MinimumSize = new Size(620, 480);
        StartPosition = FormStartPosition.CenterScreen;
        AutoScroll = true;
        Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);

        var all = new TableLayoutPanel { Dock = DockStyle.Top, AutoSize = true, ColumnCount = 1, Padding = new Padding(20, 16, 20, 16) };
        all.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        all.Controls.Add(new Label { Text = Which.Beta ? T("프레임 보간 베타 설치 도구", "Frame Interpolation Beta Installer") : T("프레임 보간 설치 도구", "Frame Interpolation Installer"), Font = Look.Font(17, true), ForeColor = Look.Text, AutoSize = true, Margin = new Padding(0, 0, 0, 2) });
        all.Controls.Add(new Label { Text = T("기기마다 한 번만 하면 됩니다. 3번까지 마치면 그 뒤로는 PC가 필요 없습니다.", "Once per device. After step 3 you no longer need the PC."), ForeColor = Look.Dim, AutoSize = true, Margin = new Padding(2, 0, 0, 12) });
        var fresh = new LinkLabel { AutoSize = true, Visible = false, Font = Look.Font(10.5f, true), LinkColor = Look.Accent, ActiveLinkColor = Look.Text, Margin = new Padding(0, 0, 0, 12) };
        fresh.LinkClicked += delegate { Process.Start(Latest); };
        all.Controls.Add(fresh);
        all.Controls.Add(devices);
        connect = new Step("1", T("기기를 USB로 연결", "Connect the device over USB"),
            T("기기의 설정 → 휴대전화 정보에서 '빌드 번호'를 7번 누르면 개발자 옵션이 생깁니다.\n설정 → 시스템 → 개발자 옵션에서 'USB 디버깅'을 켜고 케이블로 연결하세요.\n기기에 'USB 디버깅을 허용하시겠습니까?' 창이 뜨면 '항상 허용'을 체크하고 허용하세요.", "On the device, press 'Build number' 7 times under Settings → About phone to get the developer options.\nTurn on 'USB debugging' under Settings → System → Developer options and connect the cable.\nWhen the device asks 'Allow USB debugging?', tick 'Always allow' and allow it."), null);
        install = new Step("2", T("설치", "Install"),
            T("앱을 설치하고 USB로 연결합니다. 여기까지만 해도 쓸 수 있지만, 연결이 끊기면 스스로 돌아오지 못합니다.", "Installs the app and connects it over USB. That is enough to use it, but a lost connection does not come back by itself."), T("설치", "Install"));
        auto = new Step("3", T("이 기기에 등록 (권장)", "Register on this device (recommended)"),
            T("기기를 다시 켜거나 연결이 끊겨도 와이파이에서 앱이 스스로 연결합니다. 대신 앱이 adb 권한을 계속 갖습니다.\n기기를 와이파이에 연결한 뒤 누르고, 기기에 뜨는 창(최대 두 번)에서 '항상 허용'을 체크해 허용하세요.\n등록하지 않으면 기기를 켤 때마다, 그리고 연결이 끊길 때마다 아래의 '지금 USB로 연결'을 눌러야 합니다.\n등록하는 동안(최대 2분 남짓) 디버깅 포트 5555가 열렸다가 닫힙니다. 공용 와이파이에서는 하지 마세요.", "After a restart or a lost connection, the app then connects by itself over Wi-Fi. In return it keeps its adb rights.\nConnect the device to Wi-Fi first. Tick 'Always allow' in the windows on the device (up to two) and allow them.\nWithout registering, you have to press 'Connect over USB now' below after every restart and every lost connection.\nWhile registering (a little over 2 minutes at most) debugging port 5555 is open. Do not do this on public Wi-Fi."), T("등록", "Register"));
        use = new Step("4", T("기기에서 사용", "Use it on the device"), T("'프레임 보간' 앱에서 게임을 고르고 '고른 게임만'을 누르세요.\n이제 케이블을 뽑아도 됩니다. USB 디버깅은 계속 켜 두세요. 끄면 연결이 끊깁니다.", "In the Frame Interpolation app, choose your games and press 'Chosen games'.\nYou can now unplug the cable. Leave USB debugging on; turning it off ends the connection."), null);
        foreach (var s in new[] { connect, install, auto, use }) all.Controls.Add(s);
        all.Controls.Add(result);
        Link(T("사용 설명서 열기", "Open the manual (Korean)"), delegate { OpenGuide(); });
        again = Link(T("지금 USB로 연결", "Connect over USB now"), async delegate { await Work(T("연결하는 중입니다…", "Connecting…"), Start); });
        LinkLabel more = null;
        more = Link(T("자세한 기록 보기", "Show the detailed log"), delegate
        {
            log.Visible = !log.Visible;
            more.Text = log.Visible ? T("자세한 기록 숨기기", "Hide the detailed log") : T("자세한 기록 보기", "Show the detailed log");
        });
        Link(T("기록 복사", "Copy log"), delegate
        {
            Clipboard.SetText(Report());
            Say(T("기록을 복사했습니다. 문제를 알릴 때 붙여 넣으세요.", "The log has been copied. Paste it when you report a problem."), false);
        });
        all.Controls.Add(links);
        all.Controls.Add(log);
        Controls.Add(all);

        install.Button.Click += async delegate { await Work(T("앱을 설치하는 중입니다…", "Installing the app…"), Everything); };
        auto.Button.Click += async delegate { await Work(Ask, Register); };
        devices.SelectedIndexChanged += delegate { current = devices.SelectedItem as Device; Draw(); };
        var poll = new Timer { Interval = 2000, Enabled = true };
        poll.Tick += async delegate { await Probe(); };
        Shown += async delegate { Draw(); await Probe(); };
        Shown += async delegate
        {
            var v = await Task.Run(() => Newest());
            if (v == null || IsDisposed) return;
            fresh.Text = T("새 설치 도구가 나왔습니다: ", "There is a new installer: ") + v + T(" (여기를 눌러 받기)", " (press here to get it)");
            fresh.Visible = true;
        };
        FormClosing += (s, e) =>
        {
            if (!busy) return;
            e.Cancel = true;  // the device would keep its debugging port open
            MessageBox.Show(this, T("작업이 끝난 뒤에 닫을 수 있습니다.", "You can close this when the work is done."), Text);
        };
    }

    const string Latest = "https://github.com/qoqoqi/android-frame-interpolation/releases/latest";

    // The address of the latest release ends with its version. Null when this is the latest or when it cannot be found out.
    static string Newest()
    {
        if (Which.Beta) return null;  // "latest" is never a beta; the app itself finds the next one
        try
        {
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            var q = (HttpWebRequest)WebRequest.Create(Latest);
            q.Method = "HEAD";
            q.AllowAutoRedirect = false;
            q.Timeout = 10000;
            q.UserAgent = "frame-interpolation";
            using (var r = q.GetResponse())
            {
                var m = Regex.Match(r.Headers["Location"] ?? "", @"/v(\d{1,4}(\.\d{1,4}){1,3})$");
                if (!m.Success) return null;
                return Full(m.Groups[1].Value) > Assembly.GetExecutingAssembly().GetName().Version ? m.Groups[1].Value : null;
            }
        }
        catch (WebException)  // no network: not worth a word
        {
            return null;
        }
    }

    // "0.18" as 0.18.0.0: a part that is not there counts as less than 0 otherwise.
    static Version Full(string v)
    {
        var p = v.Split('.').Select(int.Parse).Concat(new[] { 0, 0, 0 }).ToArray();
        return new Version(p[0], p[1], p[2], p[3]);
    }

    LinkLabel Link(string s, EventHandler go)
    {
        var l = new LinkLabel { Text = s, AutoSize = true, LinkColor = Look.Accent, ActiveLinkColor = Look.Text, Margin = new Padding(0, 4, 24, 8) };
        l.LinkClicked += (o, e) => go(o, e);
        links.Controls.Add(l);
        return l;
    }

    // ---- what the window says ----

    void Draw()
    {
        var d = current;
        var fits = d != null && d.Sdk >= 31;
        var there = d != null && d.Version > 0;
        var fresh = there && d.Version >= version;
        if (adb == null) connect.Show(T("adb.exe를 찾지 못했습니다. 이 프로그램을 받은 폴더째로(adb 폴더 포함) 두고 실행하세요.", "adb.exe was not found. Keep this program in the folder it came in (with the adb folder) and run it there."), false, true);
        else if (d == null) connect.Show(waiting ?? T("기기를 찾는 중입니다.", "Looking for a device."), false, waiting != null);
        else if (!fits) connect.Show(d.Model + ", Android " + d.Release + T(": Android 12 이상이 필요합니다.", ": Android 12 or newer is needed."), false, true);
        else connect.Show(d.Model + ", Android " + d.Release + T(" 연결됨", " connected"), true, false);
        install.Show(!there ? "" : !fresh ? T("새 버전으로 업데이트할 수 있습니다.", "You can update to the new version.") : T("설치되어 있습니다.", "Installed."), fresh, false);
        install.Button.Text = !there ? T("설치", "Install") : !fresh ? T("업데이트", "Update") : T("다시 설치", "Install again");
        auto.Show(!there ? "" : d.Registered ? T("등록되어 있습니다. 앱의 '연결'에서 해제할 수 있습니다.", "Registered. You can unregister under 'Connection' in the app.") : fresh ? T("아직 등록하지 않았습니다. 이어서 등록해 두는 것을 권합니다.", "Not registered yet. Registering now is recommended.") : T("등록하지 않았습니다.", "Not registered."), there && d.Registered, false);
        auto.Button.Text = there && d.Registered ? T("다시 등록", "Register again") : T("등록", "Register");
        use.Show(there && d.Running ? T("준비되었습니다.", "Ready.") : there && d.Registered ? T("앱이 연결되기를 기다리는 중입니다.", "Waiting for the app to connect.") : there ? T("연결되어 있지 않습니다. 아래의 '지금 USB로 연결'을 누르세요.", "Not connected. Press 'Connect over USB now' below.") : "", there && d.Running, false);
        install.Button.Enabled = fits && !busy;
        auto.Button.Enabled = again.Enabled = fits && there && !busy;
        install.Primary(fits && !fresh && !busy);
        auto.Primary(fits && fresh && !d.Registered && !busy);
        devices.Enabled = !busy;
    }

    void Say(string s, bool bad)
    {
        result.Text = s;
        result.ForeColor = bad ? Look.Warn : Look.Accent;
    }

    string waiting, after;  // after: what to add when the work went well

    async Task Probe()
    {
        if (busy || probing || adb == null) return;
        probing = true;
        try
        {
            string why = null;
            var found = await Task.Run(() => Find(out why));
            if (busy || IsDisposed) return;
            waiting = why;
            var keep = current == null ? null : current.Serial;
            var same = devices.Items.Count == found.Count && found.Select((d, i) => ((Device)devices.Items[i]).Serial == d.Serial).All(x => x);
            current = found.FirstOrDefault(d => d.Serial == keep) ?? found.FirstOrDefault();
            if (same) for (var i = 0; i < found.Count; ++i) devices.Items[i] = found[i];
            else
            {
                devices.Items.Clear();
                devices.Items.AddRange(found.ToArray());
            }
            devices.Visible = found.Count > 1;
            if (current != null) devices.SelectedItem = current;
            Draw();
        }
        finally
        {
            probing = false;
        }
    }

    List<Device> Find(out string why)
    {
        why = null;
        var all = new List<Device>();
        foreach (Match m in Regex.Matches(Adb(null, "devices", 15), @"^(\S+)\t(\S+)", RegexOptions.Multiline))
        {
            if (m.Groups[2].Value == "unauthorized") why = T("기기 화면에서 USB 디버깅을 허용해 주세요. 창이 안 보이면 케이블을 뽑았다 다시 꽂으세요.", "Allow USB debugging on the device. If no window shows, unplug the cable and plug it in again.");
            if (m.Groups[2].Value == "offline") why = T("기기가 응답하지 않습니다. 화면 잠금을 풀고 케이블을 뽑았다 다시 꽂으세요.", "The device does not answer. Unlock it, unplug the cable and plug it in again.");
            if (m.Groups[2].Value != "device") continue;
            var d = new Device { Serial = m.Groups[1].Value };
            var t = Shell(d.Serial, "echo N=$(getprop ro.serialno); echo M=$(getprop ro.product.model); echo R=$(getprop ro.build.version.release); echo S=$(getprop ro.build.version.sdk); echo B=$(pidof " + Helper + "); "
                + "pm path " + Package + " >/dev/null && dumpsys package " + Package + " | grep -E 'versionCode=|WRITE_SECURE_SETTINGS: granted'", 10);
            d.Model = Get(t, @"^M=(.+)$") ?? d.Serial;
            d.Release = Get(t, @"^R=(.+)$") ?? "?";
            d.Sdk = int.Parse(Get(t, @"^S=(\d+)") ?? "0");
            d.Version = int.Parse(Get(t, @"versionCode=(\d+)") ?? "0");
            d.Registered = t.Contains("granted=true");
            d.Running = Get(t, @"^B=(\d+)") != null;
            d.Hardware = Get(t, @"^N=(.+)$") ?? d.Serial;
            if (d.Sdk > 0) all.Add(d);
        }
        // A device that is also connected over Wi-Fi is there twice, and the registration restarts the daemon under a
        // Wi-Fi connection: the cable goes first, and the other one is left out.
        return all.OrderBy(d => d.Serial == d.Hardware ? 0 : 1).GroupBy(d => d.Hardware).Select(g => g.First()).ToList();
    }

    static string Get(string t, string pattern)
    {
        var m = Regex.Match(t, pattern, RegexOptions.Multiline);
        return m.Success ? m.Groups[1].Value.Trim() : null;
    }

    // ---- the work; everything below runs in the background and returns null or what went wrong ----

    async Task Work(string what, Func<string, string> job)
    {
        if (busy || current == null) return;
        busy = true;
        Say(what, false);
        Draw();
        UseWaitCursor = true;
        after = null;
        var serial = current.Serial;
        string bad;
        try
        {
            bad = await Task.Run(() => job(serial));
        }
        catch (Exception e)
        {
            bad = T("문제가 생겼습니다: ", "Something went wrong: ") + e.Message;
        }
        UseWaitCursor = false;
        busy = false;
        while (probing) await Task.Delay(50);
        await Probe();
        var next = current != null && !current.Registered ? T("설치하고 연결했습니다. 이제 3번에서 등록해 두면 연결이 끊겨도 스스로 돌아옵니다.", "Installed and connected. If you register in step 3 now, a lost connection comes back by itself.") : T("끝났습니다. 기기에서 '프레임 보간' 앱을 쓰면 됩니다.", "Done. You can use the Frame Interpolation app on the device.");
        Say(bad ?? next + (after ?? ""), bad != null);
    }

    // From nothing to a working app. The registration is the user's own decision.
    string Everything(string serial)
    {
        var before = Broker(serial);
        var bad = Install(serial);
        if (bad != null) return bad;
        Tell(T("설치했습니다. 이어서 연결합니다…", "Installed. Connecting now…"));
        // after an update the running part replaces itself; give it the time
        var now = before;
        for (var end = DateTime.Now.AddSeconds(20); before != null && (now == null || now == before) && DateTime.Now < end; now = Broker(serial)) System.Threading.Thread.Sleep(1000);
        if (now == null || now == before) bad = Start(serial);
        Shell(serial, "input keyevent KEYCODE_WAKEUP; am start --display 0 -n " + Package + "/" + Code + ".MainActivity", 10);
        return bad;
    }

    // The process id of the running part, or null.
    string Broker(string serial)
    {
        return Get(Shell(serial, "echo B=$(pidof " + Helper + ")", 10), @"^B=(\d+)");
    }

    void Tell(string s)
    {
        if (IsHandleCreated) BeginInvoke(new Action(() => Say(s, false)));
    }

    string Install(string serial)
    {
        var apk = Path.Combine(Path.GetTempPath(), "fgcontrol-" + Guid.NewGuid().ToString("N") + ".apk");
        try
        {
            File.WriteAllBytes(apk, Resource("apk"));
            var t = Adb(serial, "install -r \"" + apk + "\"", 120);
            if (t.Contains("Success")) return null;
            if (t.Contains("INSTALL_FAILED_UPDATE_INCOMPATIBLE")) return T("다른 서명으로 만든 앱이 이미 있습니다. 기기에서 '프레임 보간' 앱을 지우고 다시 설치하세요. 앱 설정은 사라집니다.", "An app with a different signature is already there. Remove the Frame Interpolation app from the device and install again. Its settings will be lost.");
            if (t.Contains("INSTALL_FAILED_VERSION_DOWNGRADE")) return T("기기에 더 새로운 버전이 있습니다.", "The device already has a newer version.");
            if (t.Contains("INSTALL_FAILED_USER_RESTRICTED")) return T("기기가 USB 설치를 막았습니다. 개발자 옵션에서 'USB를 통한 설치'를 켜고, 기기에 뜨는 창에서 허용한 뒤 다시 시도하세요.", "The device blocked installing over USB. Turn on 'Install via USB' in the developer options, allow it in the window on the device and try again.");
            if (t.Contains("INSUFFICIENT_STORAGE")) return T("기기의 저장 공간이 부족합니다. 공간을 비우고 다시 시도하세요.", "The device is out of storage. Free some space and try again.");
            if (t.Contains("INSTALL_FAILED_VERIFICATION_FAILURE")) return T("기기의 앱 검사가 설치를 막았습니다. 기기에 뜬 창을 확인하거나, 개발자 옵션의 'USB를 통해 설치된 앱 확인'을 살펴보세요.", "The device's app check blocked the installation. Look at the window on the device, or at 'Verify apps over USB' in the developer options.");
            var code = Regex.Match(t, @"INSTALL_[A-Z_]+").Value;
            return T("설치하지 못했습니다", "Could not install") + (code.Length > 0 ? " (" + code + ")" : "") + T(". 기기에 확인 창이 떠 있으면 허용하고 다시 시도하세요. 삼성 기기는 '보안 위험 자동 차단'이 켜져 있으면 막힐 수 있습니다.", ". If the device is asking for confirmation, allow it and try again. On Samsung devices, 'Auto Blocker' can block this.");
        }
        finally
        {
            File.Delete(apk);
        }
    }

    /** Why the app turned the registration token down (Starter.takeToken writes the reason). */
    static string TokenProblem(string why)
    {
        if (why == "no-token") return T("앱이 등록 토큰을 찾지 못했습니다. 앱과 설치 도구가 같은 묶음의 것인지 확인하고 다시 시도하세요.", "The app did not find the registration token. Check that the app and the installer came in the same download and try again.");
        if (why == "undeletable") return T("앱이 등록 토큰을 지우지 못했습니다. 앱을 한 번 열었다 닫은 뒤 다시 시도하세요. 계속되면 진단 정보를 보내 주세요.", "The app could not delete the registration token. Open and close the app once and try again. If it keeps happening, please send the diagnostics.");
        if (why == "stale") return T("등록 토큰이 너무 오래됐습니다. 기기 시계가 맞는지 확인하고 다시 시도하세요.", "The registration token is too old. Check that the device's clock is right and try again.");
        return T("앱이 등록 토큰을 받아들이지 않았습니다(", "The app did not accept the registration token (") + why + T("). 다시 시도하세요.", "). Try again.");
    }

    // The daemon has to listen on the network for a moment so that the app on the device can reach it.
    string Register(string serial)
    {
        bool ok = false, refused = false;
        // Before the port opens: without Wi-Fi the last step, connecting by itself, cannot work.
        if (Shell(serial, "echo W=$(settings get global wifi_on)", 10).Contains("W=0")) return T("기기의 와이파이가 꺼져 있습니다. 와이파이에 연결한 뒤 다시 누르세요.", "Wi-Fi is off on the device. Connect to Wi-Fi and press again.");
        Shell(serial, "rm -f " + Done + " " + Refused + "; input keyevent KEYCODE_WAKEUP; wm dismiss-keyguard", 10);
        try
        {
            Adb(serial, "tcpip 5555", 15);
            if (!Back(serial)) return T("기기와 연결이 끊겼습니다. 케이블을 다시 꽂고 시도하세요.", "The device was disconnected. Plug the cable in again and retry.");
            // The intent that wakes the app can be sent by any app on the device, so it authorizes nothing. What
            // authorizes registration is this one-time token, written over adb shell into the app's own folder,
            // where other apps cannot write. The app checks it, deletes it, and only then registers.
            var token = new byte[32];
            using (var rng = new RNGCryptoServiceProvider()) rng.GetBytes(token);
            // The app makes its own folder when it opens; a folder the shell made first might not be the app's to delete in.
            Shell(serial, "rm -f " + Result + "; am start --display 0 -n " + Package + "/" + Code + ".MainActivity; for i in 1 2 3 4 5 6 7 8 9 10; do [ -d " + Files + " ] && break; sleep 0.5; done; mkdir -p " + Files, 15);
            Shell(serial, "printf '5555 " + BitConverter.ToString(token).Replace("-", "").ToLowerInvariant() + "' > " + Token, 10);
            if (!Shell(serial, "ls " + Token + " 2>/dev/null", 10).Contains(Token)) return T("기기에 등록 토큰을 쓰지 못했습니다. 저장 공간을 확인하고 다시 시도하세요.", "Could not write the registration token to the device. Check its storage and try again.");
            Shell(serial, "am start --display 0 -n " + Package + "/" + Code + ".MainActivity --ei enroll 5555", 15);
            var began = false;
            var late = DateTime.Now.AddSeconds(20);
            for (var end = DateTime.Now.AddSeconds(125); !ok && !refused && DateTime.Now < end; System.Threading.Thread.Sleep(1000))
            {
                var there = Shell(serial, "ls " + Done + " " + Refused + " 2>/dev/null; echo R=$(cat " + Result + " 2>/dev/null)", 10);
                ok = there.Contains(Done);
                refused = there.Contains(Refused);
                var r = Regex.Match(there, "R=(.*)").Groups[1].Value.Trim();
                if (!ok && !refused && r.Length > 0 && r != "started") return TokenProblem(r);
                began |= r.Length > 0;
                // The app answers at once. Without an answer no window will ever come up on the device, so do not tell the user to look for one.
                if (!ok && !refused && !began && DateTime.Now > late) return T("앱이 등록 요청을 받지 못했습니다. 기기에서 '프레임 보간' 앱을 최근 앱 목록에서 닫고 다시 누르세요.", "The app did not receive the registration request. Close the Frame Interpolation app in the recent apps on the device and press again.");
            }
        }
        finally
        {
            Adb(serial, "usb", 15);
            Back(serial);
            Shell(serial, "rm -f " + Done + " " + Refused + " " + Token + " " + Result, 10);
            if (!ok && Broker(serial) == null) Start(serial);  // the restart of the daemon ended it: leave the device as connected as it was
        }
        if (Shell(serial, "echo P=$(getprop service.adb.tcp.port)", 10).Contains("P=5555")) return T("디버깅 포트를 닫지 못했습니다. 기기를 다시 시작해 주세요.", "The debugging port could not be closed. Please restart the device.");
        if (refused) return T("기기가 앱에 권한을 주지 않았습니다. 개발자 옵션에서 'USB 디버깅(보안 설정)'이나 '권한 모니터링 사용 안 함'이 있으면 켜고 다시 등록하세요. 등록하지 않아도 '지금 USB로 연결'로 쓸 수 있습니다.", "The device did not give the app the permission. If the developer options have 'USB debugging (Security settings)' or 'Disable permission monitoring', turn it on and register again. Without registering you can still use 'Connect over USB now'.");
        if (!ok) return T("등록하지 못했습니다. 기기 화면을 켜 두고, 뜨는 창에서 '항상 허용'을 체크한 뒤 허용을 눌러 주세요.", "Could not register. Keep the device's screen on, tick 'Always allow' in the window that comes up and allow it.");
        // Let the app connect by itself once, so that the device asks about wireless debugging now and not after a reboot.
        Shell(serial, "input keyevent KEYCODE_WAKEUP; am start --display 0 -n " + Package + "/" + Code + ".MainActivity", 10);
        for (var end = DateTime.Now.AddSeconds(70); DateTime.Now < end; System.Threading.Thread.Sleep(1000))
        {
            if (Broker(serial) == null) continue;
            // Android drops a key seven days after its registration unless the user has switched that off (AdbDebuggingManager).
            if (!Shell(serial, "echo K=$(settings get global adb_allowed_connection_time)", 10).Contains("K=0"))
                after = T("\n안드로이드는 등록을 7일 뒤에 지웁니다. 계속 쓰려면 개발자 옵션에서 'adb 승인 시간 제한 사용 중지'를 켜 두세요.", "\nAndroid removes the registration after 7 days. To keep it, turn on 'Disable adb authorization timeout' in the developer options.");
            return null;
        }
        return Start(serial) ?? T("지금은 연결했지만 와이파이 자동 연결은 확인하지 못했습니다. 기기의 와이파이를 켜고 '다시 등록'을 눌러 주세요. 계속 안 되면 앱 정보의 '진단 정보 복사'로 알려 주세요.", "Connected for now, but the automatic connection over Wi-Fi could not be confirmed. Turn on Wi-Fi on the device and press 'Register again'. If it keeps failing, let me know with 'Copy diagnostics' on the About page of the app.");
    }

    bool Back(string serial)
    {
        System.Threading.Thread.Sleep(2000);
        for (var end = DateTime.Now.AddSeconds(30); DateTime.Now < end; System.Threading.Thread.Sleep(500)) if (Adb(serial, "get-state", 5).Trim() == "device") return true;
        return false;
    }

    string Start(string serial)
    {
        var t = Shell(serial, "p=$(pm path " + Package + " | head -1 | cut -d: -f2); CLASSPATH=$p setsid app_process / --nice-name=" + Helper + " " + Code + ".Broker $p </dev/null >" + Log + " 2>&1 & for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do sleep 0.5; grep -qE 'broker running|시작 실패' " + Log + " && break; done; cat " + Log, 20);
        return t.Contains("broker running") ? null : T("연결하지 못했습니다. 잠시 뒤 다시 시도하세요.", "Could not connect. Try again in a moment.");
    }

    // ---- adb ----

    static string FindAdb()
    {
        var places = new List<string> { Path.Combine(Here, "adb"), Here, @"C:\platform-tools", Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), @"Android\Sdk\platform-tools") };
        places.AddRange((Environment.GetEnvironmentVariable("PATH") ?? "").Split(';').Where(p => p.Length > 0 && p.IndexOfAny(Path.GetInvalidPathChars()) < 0));
        return places.Select(p => Path.Combine(p.Trim(), "adb.exe")).FirstOrDefault(File.Exists);
    }

    string Shell(string serial, string command, int seconds)
    {
        return Adb(serial, "shell \"" + command + "\"", seconds);  // no command here contains a double quote
    }

    string Adb(string serial, string arguments, int seconds)
    {
        var text = new StringBuilder();
        using (var p = new Process())
        {
            p.StartInfo = new ProcessStartInfo(adb, (serial == null ? "" : "-s " + serial + " ") + arguments)
            {
                UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true, StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8
            };
            DataReceivedEventHandler add = (s, e) => { if (e.Data != null) lock (text) text.Append(e.Data).Append('\n'); };
            p.OutputDataReceived += add;
            p.ErrorDataReceived += add;
            p.Start();
            p.BeginOutputReadLine();
            p.BeginErrorReadLine();
            if (p.WaitForExit(seconds * 1000)) WaitOutput(p);
            else try { p.Kill(); } catch (InvalidOperationException) { }
        }
        string t;
        lock (text) t = text.ToString();
        if (busy) Note("> adb " + arguments + "\r\n" + t.Replace("\n", "\r\n"));
        return t;
    }

    // The first adb command starts a server that keeps our pipes open, so do not wait for their end without a limit.
    static void WaitOutput(Process p)
    {
        Task.Run(() => { try { p.WaitForExit(); } catch (InvalidOperationException) { } catch (SystemException) { } }).Wait(1000);
    }

    void Note(string s)
    {
        if (IsHandleCreated) BeginInvoke(new Action(() => log.AppendText(s)));
    }

    static byte[] Resource(string name)
    {
        using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream(name))
        using (var m = new MemoryStream())
        {
            s.CopyTo(m);
            return m.ToArray();
        }
    }

    /** For the user to pass on. Serial numbers, network addresses and the user's folder stay out. */
    string Report()
    {
        var d = current;
        var s = "설치도구 " + Assembly.GetExecutingAssembly().GetName().Version + ", " + Environment.OSVersion + (Environment.Is64BitOperatingSystem ? " 64비트" : " 32비트") + ", adb " + (adb == null ? "없음" : adb.StartsWith(Here) ? "함께 받은 것" : "PC에 있던 것")
            + "\r\n기기: " + (d == null ? waiting ?? "찾지 못함" : d.Model + ", Android " + d.Release + ", 앱 " + d.Version + ", 등록 " + (d.Registered ? "함" : "안 함") + ", 연결 " + (d.Running ? "됨" : "안 됨"))
            + "\r\n표시된 문구: " + result.Text + "\r\n\r\n" + log.Text;
        foreach (Device x in devices.Items) s = s.Replace(x.Serial, "(기기)");
        if (d != null) s = s.Replace(d.Serial, "(기기)");
        s = Regex.Replace(s, @"(?m)^(> adb -s )\S+", "$1(기기)");
        s = s.Replace(Here, @".\").Replace(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "(사용자 폴더)");
        return Regex.Replace(s, @"\b(?!127\.)\d{1,3}(\.\d{1,3}){3}\b", "(주소)");
    }

    void OpenGuide()
    {
        var f = Path.Combine(Here, "사용설명서.html");
        if (File.Exists(f)) Process.Start(f);
        else Say(T("사용설명서.html이 이 프로그램과 같은 폴더에 없습니다.", "The manual (사용설명서.html) is not in the same folder as this program."), true);
    }
}

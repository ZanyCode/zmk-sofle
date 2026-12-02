using System.Drawing;
using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;
using System.Windows.Threading;
using Microsoft.Win32;
using Forms = System.Windows.Forms;

namespace SofleManager;

/// <summary>
/// The notification area icon: two battery bars (left half, right half) drawn from
/// KeyboardService, the levels in the tooltip. Click: open the window; menu: open, exit.
/// </summary>
public sealed class TrayIcon : IDisposable
{
    private readonly KeyboardService _service;
    private readonly Dispatcher _dispatcher;
    private readonly Forms.NotifyIcon _icon;
    private IntPtr _handle;

    public TrayIcon(KeyboardService service, Dispatcher dispatcher, Action open, Action exit)
    {
        _service = service;
        _dispatcher = dispatcher;
        var menu = new Forms.ContextMenuStrip();
        var openItem = menu.Items.Add("Open Sofle Manager", null, (_, _) => open());
        openItem.Font = new Font(openItem.Font, System.Drawing.FontStyle.Bold);
        menu.Items.Add(new Forms.ToolStripSeparator());
        menu.Items.Add("Exit", null, (_, _) => exit());

        _icon = new Forms.NotifyIcon { ContextMenuStrip = menu, Visible = true };
        _icon.MouseClick += (_, e) => { if (e.Button == Forms.MouseButtons.Left) open(); };
        _service.Changed += OnChanged;
        SystemEvents.UserPreferenceChanged += OnUserPreferenceChanged;
        Update();
    }

    private void OnChanged() => _dispatcher.InvokeAsync(Update);

    // The taskbar switched between light and dark.
    private void OnUserPreferenceChanged(object sender, UserPreferenceChangedEventArgs e) => _dispatcher.InvokeAsync(Update);

    private void Update()
    {
        bool connected = _service.Client != null;
        int? left = _service.LeftBattery, right = _service.RightBattery;

        string Level(int? millivolts) => millivolts is int ? KeyboardService.Volts(millivolts) : "–";
        _icon.Text = !connected
            ? "Sofle: not connected"
            : $"Sofle: left {Level(_service.LeftMillivolts)}, right {Level(_service.RightMillivolts)}{(_service.Client!.IsBluetooth ? "" : " (USB)")}";

        var old = _handle;
        using (var bitmap = Draw(connected, left, right))
        {
            _handle = bitmap.GetHicon();
        }
        _icon.Icon = Icon.FromHandle(_handle);
        if (old != IntPtr.Zero) DestroyIcon(old);
    }

    private static Bitmap Draw(bool connected, int? left, int? right)
    {
        int size = Forms.SystemInformation.SmallIconSize.Width;
        var bitmap = new Bitmap(size, size);
        using var g = Graphics.FromImage(bitmap);
        g.SmoothingMode = SmoothingMode.None;
        g.Clear(Color.Transparent);

        bool lightTaskbar = LightTaskbar();
        var outline = lightTaskbar ? Color.FromArgb(32, 32, 32) : Color.FromArgb(240, 240, 240);
        var dim = Color.FromArgb(110, outline);

        // Two upright batteries, each a little under half the width, with a cap on top.
        float unit = size / 16f;
        float width = 6 * unit, gap = 2 * unit, top = 2 * unit, capHeight = 1.5f * unit, bottom = size - 0.5f * unit;
        float pen = Math.Max(1, (int)Math.Round(unit));
        DrawBattery(g, 1 * unit, connected ? left : null, connected ? outline : dim);
        DrawBattery(g, 1 * unit + width + gap, connected ? right : null, connected && right != null ? outline : dim);
        return bitmap;

        void DrawBattery(Graphics g, float x, int? percent, Color color)
        {
            float bodyTop = top + capHeight;
            using var stroke = new Pen(color, pen) { Alignment = PenAlignment.Inset };
            using var capBrush = new SolidBrush(color);
            g.FillRectangle(capBrush, x + width / 3, top, width / 3, capHeight);
            g.DrawRectangle(stroke, x, bodyTop, width, bottom - bodyTop);
            if (percent is not int p) return;

            float inner = bottom - bodyTop - 2 * pen - 2 * unit;
            float height = Math.Max(unit, inner * Math.Clamp(p, 0, 100) / 100f);
            using var fill = new SolidBrush(p >= 30 ? Color.FromArgb(76, 194, 110) : p >= 15 ? Color.FromArgb(232, 170, 40) : Color.FromArgb(232, 72, 72));
            g.FillRectangle(fill, x + pen + unit, bottom - pen - unit - height, width - 2 * pen - 2 * unit, height);
        }
    }

    private static bool LightTaskbar()
    {
        using var key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize");
        return key?.GetValue("SystemUsesLightTheme") is int v && v != 0;
    }

    [DllImport("user32.dll")]
    private static extern bool DestroyIcon(IntPtr handle);

    public void Dispose()
    {
        _service.Changed -= OnChanged;
        SystemEvents.UserPreferenceChanged -= OnUserPreferenceChanged;
        _icon.Visible = false;
        _icon.Dispose();
        if (_handle != IntPtr.Zero) DestroyIcon(_handle);
    }
}

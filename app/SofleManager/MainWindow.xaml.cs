using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using Microsoft.Web.WebView2.Core;

namespace SofleManager;

/// <summary>
/// Hosts the web UI. Normally it loads the built files from wwwroot next to the exe through a
/// virtual host; with --dev (or SOFLE_DEV_URL) it loads the Vite dev server instead, for hot
/// reload while working on app/web (start it with: npm run dev, in app/web).
/// </summary>
public partial class MainWindow : Window
{
    private const string VirtualHost = "app.sofle";
    private const string DefaultDevUrl = "http://localhost:5173";

    private readonly WebBridge _bridge;

    /// <summary>Done when the window has handed the keyboard connection back (after Closed).</summary>
    public Task Released { get; private set; } = Task.CompletedTask;

    public MainWindow(KeyboardService service)
    {
        InitializeComponent();

        // Big enough for the overview and the keyboard without scrollbars, but never larger
        // than the screen's free area (in device-independent pixels, so scaling is included).
        var work = SystemParameters.WorkArea;
        Width = Math.Min(1440, work.Width - 32);
        Height = Math.Min(1000, work.Height - 16);

        // Dark is the app's default look (a light variant exists in app.css, without a switch yet).
        const bool dark = true;
        var background = dark ? Color.FromRgb(0x0c, 0x0f, 0x15) : Color.FromRgb(0xf4, 0xf5, 0xf9);
        Background = new SolidColorBrush(background);
        WebView.DefaultBackgroundColor = System.Drawing.Color.FromArgb(background.R, background.G, background.B);
        SourceInitialized += (_, _) => UseDarkTitleBar(dark);

        _bridge = new WebBridge(WebView, Dispatcher, service);
        Loaded += async (_, _) => await InitializeWebViewAsync();

        // Windows switches keyboard layouts per window in front; follow it so legends stay right.
        var layoutTimer = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromSeconds(1) };
        layoutTimer.Tick += (_, _) => { if (IsActive) _bridge.CheckKeyboardLayout(); };
        layoutTimer.Start();
        Closing += (_, e) =>
        {
            if (_bridge.UpdateRunning)
            {
                e.Cancel = true;
                MessageBox.Show(this, "A firmware update is running. Wait for it to finish or stop it first.", "Sofle Manager");
            }
        };
        Closed += (_, _) =>
        {
            layoutTimer.Stop();
            Released = _bridge.DisposeAsync().AsTask();
        };
    }

    private async Task InitializeWebViewAsync()
    {
        string dataFolder = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "zmk-sofle", "WebView2");
        var environment = await CoreWebView2Environment.CreateAsync(null, dataFolder);
        await WebView.EnsureCoreWebView2Async(environment);

        var core = WebView.CoreWebView2;
        string? devUrl = Environment.GetEnvironmentVariable("SOFLE_DEV_URL")
                         ?? (Environment.GetCommandLineArgs().Contains("--dev") ? DefaultDevUrl : null);
        core.Settings.IsStatusBarEnabled = false;
        core.Settings.AreDevToolsEnabled = devUrl != null;
        core.Settings.AreDefaultContextMenusEnabled = devUrl != null;
        core.Settings.IsZoomControlEnabled = false;
        core.WebMessageReceived += (_, e) => _bridge.OnMessage(e.WebMessageAsJson);

        if (devUrl != null)
        {
            core.Navigate(devUrl);
        }
        else
        {
            core.SetVirtualHostNameToFolderMapping(VirtualHost, Path.Combine(AppContext.BaseDirectory, "wwwroot"),
                CoreWebView2HostResourceAccessKind.Deny);
            core.Navigate($"https://{VirtualHost}/index.html");
        }
    }

    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attribute, ref int value, int size);

    private void UseDarkTitleBar(bool dark)
    {
        const int DwmwaUseImmersiveDarkMode = 20;
        int value = dark ? 1 : 0;
        DwmSetWindowAttribute(new WindowInteropHelper(this).Handle, DwmwaUseImmersiveDarkMode, ref value, sizeof(int));
    }
}

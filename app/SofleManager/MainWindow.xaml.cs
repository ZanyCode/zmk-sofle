using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using Microsoft.Web.WebView2.Core;
using Microsoft.Win32;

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

    public MainWindow()
    {
        InitializeComponent();

        bool dark = IsDarkTheme();
        var background = dark ? Color.FromRgb(0x0c, 0x0f, 0x15) : Color.FromRgb(0xf4, 0xf5, 0xf9);
        Background = new SolidColorBrush(background);
        WebView.DefaultBackgroundColor = System.Drawing.Color.FromArgb(background.R, background.G, background.B);
        SourceInitialized += (_, _) => UseDarkTitleBar(dark);

        _bridge = new WebBridge(WebView, Dispatcher);
        Loaded += async (_, _) => await InitializeWebViewAsync();
        Closed += async (_, _) => await _bridge.DisposeAsync();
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

    private static bool IsDarkTheme()
    {
        using var key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize");
        return key?.GetValue("AppsUseLightTheme") is int light && light == 0;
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

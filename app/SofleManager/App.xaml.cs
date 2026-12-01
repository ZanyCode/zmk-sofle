using System.IO;
using System.Windows;

namespace SofleManager;

/// <summary>
/// Starts the keyboard connection and the tray icon, then the window (not with --tray, which
/// autostart uses). Closing the window leaves the app in the tray; Exit in its menu ends it.
/// One instance per exe folder: starting it again shows the running one's window.
/// </summary>
public partial class App : Application
{
    private Mutex? _single;
    private EventWaitHandle? _showSignal;
    private KeyboardService? _service;
    private TrayIcon? _tray;
    private MainWindow? _window;

    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);

        // Named after the exe's folder: the installed copy and a development build each run once.
        string name = "SofleManager-" + Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(
            System.Text.Encoding.UTF8.GetBytes(Path.GetFullPath(AppContext.BaseDirectory).ToLowerInvariant())))[..16];
        _single = new Mutex(true, name, out bool first);
        _showSignal = new EventWaitHandle(false, EventResetMode.AutoReset, name + "-show");
        if (!first)
        {
            _showSignal.Set();
            Shutdown();
            return;
        }
        new Thread(() =>
        {
            while (_showSignal.WaitOne())
            {
                Dispatcher.InvokeAsync(ShowWindow);
            }
        }) { IsBackground = true, Name = "Show window signal" }.Start();

        AppLog.Write($"Started {(e.Args.Length > 0 ? string.Join(" ", e.Args) : "(window)")} from {AppContext.BaseDirectory}");
        _service = new KeyboardService();
        _service.Start();
        _tray = new TrayIcon(_service, Dispatcher, ShowWindow, ExitApp);

        if (!e.Args.Contains("--tray"))
        {
            ShowWindow();
        }
    }

    private void ShowWindow()
    {
        if (_service == null) return;
        if (_window == null)
        {
            _window = new MainWindow(_service);
            _window.Closed += (_, _) => _window = null;
            _window.Show();
        }
        if (_window.WindowState == WindowState.Minimized) _window.WindowState = WindowState.Normal;
        _window.Activate();
    }

    private async void ExitApp()
    {
        if (_window != null)
        {
            var window = _window;
            window.Close();
            if (_window != null) return;  // An update runs: the window stays.
            await window.Released;
        }
        AppLog.Write("Exit");
        _tray?.Dispose();
        _tray = null;
        if (_service != null) await _service.DisposeAsync();
        Shutdown();
    }
}

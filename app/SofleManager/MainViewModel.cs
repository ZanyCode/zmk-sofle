using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Windows.Input;
using System.Windows.Threading;
using SofleManager.Core;

namespace SofleManager;

/// <summary>State of the main window: connection, versions and battery levels.</summary>
public sealed class MainViewModel : INotifyPropertyChanged
{
    private static readonly TimeSpan StatusInterval = TimeSpan.FromSeconds(5);

    private readonly DispatcherTimer _statusTimer;
    private RpcClient? _client;
    private bool _busy;

    public MainViewModel()
    {
        _statusTimer = new DispatcherTimer { Interval = StatusInterval };
        _statusTimer.Tick += async (_, _) => await RefreshAsync(includeInfo: string.IsNullOrEmpty(RightCommit));
        ConnectCommand = new RelayCommand(async () => await ConnectAsync(), () => !_busy && _client == null);
        DisconnectCommand = new RelayCommand(async () => await DisconnectAsync(), () => !_busy && _client != null);
        RefreshCommand = new RelayCommand(async () => await RefreshAsync(includeInfo: true), () => !_busy && _client != null);
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    public ICommand ConnectCommand { get; }
    public ICommand DisconnectCommand { get; }
    public ICommand RefreshCommand { get; }

    public ConnectionPreference[] Preferences { get; } = Enum.GetValues<ConnectionPreference>();

    public ConnectionPreference Preference { get; set => Set(ref field, value); } = ConnectionPreference.Auto;

    public bool IsConnected => _client != null;
    public string ConnectionText { get; private set => Set(ref field, value); } = "Not connected";
    public string? ErrorText { get; private set => Set(ref field, value); }

    public string KeyboardName { get; private set => Set(ref field, value); } = "–";
    public string Serial { get; private set => Set(ref field, value); } = "–";
    public string ZmkVersion { get; private set => Set(ref field, value); } = "–";
    public string LeftCommit { get; private set => Set(ref field, value); } = "–";
    public string RightCommit { get; private set => Set(ref field, value); } = "";

    public int LeftBattery { get; private set => Set(ref field, value); }
    public int RightBattery { get; private set => Set(ref field, value); }
    public bool RightConnected { get; private set => Set(ref field, value); }
    public string RightState { get; private set => Set(ref field, value); } = "–";

    public string Output { get; private set => Set(ref field, value); } = "–";
    public string UsbPower { get; private set => Set(ref field, value); } = "–";

    private async Task ConnectAsync()
    {
        SetBusy(true);
        ErrorText = null;
        ConnectionText = "Connecting …";
        try
        {
            _client = await KeyboardConnector.ConnectAsync(Preference);
            _client.Disconnected += () => System.Windows.Application.Current.Dispatcher.InvokeAsync(OnDisconnected);
            ConnectionText = $"Connected over {_client.Description}";
            OnPropertyChanged(nameof(IsConnected));
            await RefreshAsync(includeInfo: true);
            _statusTimer.Start();
        }
        catch (RpcException e)
        {
            ConnectionText = "Not connected";
            ErrorText = e.Message;
        }
        finally
        {
            SetBusy(false);
        }
    }

    private async Task DisconnectAsync()
    {
        _statusTimer.Stop();
        if (_client != null)
        {
            await _client.DisposeAsync();
        }
        _client = null;
        ConnectionText = "Not connected";
        OnPropertyChanged(nameof(IsConnected));
        CommandManager.InvalidateRequerySuggested();
    }

    private void OnDisconnected()
    {
        _statusTimer.Stop();
        _client = null;
        ConnectionText = "Not connected";
        ErrorText = "The keyboard disconnected.";
        OnPropertyChanged(nameof(IsConnected));
        CommandManager.InvalidateRequerySuggested();
    }

    private async Task RefreshAsync(bool includeInfo)
    {
        var client = _client;
        if (client == null)
        {
            return;
        }

        try
        {
            if (includeInfo)
            {
                ShowInfo(await client.GetInfoAsync());
            }
            ShowStatus(await client.GetStatusAsync());
            ErrorText = null;
        }
        catch (RpcException e)
        {
            ErrorText = e.Message;
        }
    }

    private void ShowInfo(Zmk.Device.Info info)
    {
        KeyboardName = info.Name;
        Serial = Convert.ToHexString(info.SerialNumber.ToByteArray());
        ZmkVersion = info.Left?.ZmkVersion ?? "–";
        LeftCommit = OrUnknown(info.Left?.Commit);
        RightCommit = info.Right == null ? "" : OrUnknown(info.Right.Commit);
    }

    private void ShowStatus(Zmk.Device.Status status)
    {
        LeftBattery = (int)(status.Left?.BatteryPercent ?? 0);
        RightConnected = status.Right?.Connected == true;
        RightBattery = RightConnected ? (int)status.Right!.BatteryPercent : 0;
        RightState = RightConnected ? "Connected" : "Not connected";
        Output = status.Output switch
        {
            Zmk.Device.Output.Usb => "USB",
            Zmk.Device.Output.Ble => $"Bluetooth, profile {status.BleProfile + 1}",
            _ => "None",
        } + (status.Output == Zmk.Device.Output.Ble && !status.BleProfileConnected ? " (not connected)" : "");
        UsbPower = status.UsbPowered ? "Plugged in" : "Battery";
    }

    private static string OrUnknown(string? value) => string.IsNullOrEmpty(value) ? "unknown" : value;

    private void SetBusy(bool busy)
    {
        _busy = busy;
        CommandManager.InvalidateRequerySuggested();
    }

    private void Set<T>(ref T field, T value, [CallerMemberName] string? name = null)
    {
        if (!EqualityComparer<T>.Default.Equals(field, value))
        {
            field = value;
            OnPropertyChanged(name);
        }
    }

    private void OnPropertyChanged(string? name) => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
}

public sealed class RelayCommand(Func<Task> execute, Func<bool> canExecute) : ICommand
{
    public event EventHandler? CanExecuteChanged
    {
        add => CommandManager.RequerySuggested += value;
        remove => CommandManager.RequerySuggested -= value;
    }

    public bool CanExecute(object? parameter) => canExecute();

    public async void Execute(object? parameter) => await execute();
}

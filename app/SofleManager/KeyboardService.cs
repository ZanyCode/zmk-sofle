using SofleManager.Core;

namespace SofleManager;

/// <summary>
/// The app's one connection to the keyboard, shared by the tray icon and the window. It connects
/// by itself over Bluetooth as soon as Windows is connected to the keyboard (checked every few
/// seconds on this PC, nothing goes over the air) and reads the battery levels from it: once on
/// connecting, then every few minutes, and from live battery events while the window has them
/// subscribed. The window may take the connection over, switch to USB or let go of it; while it
/// holds it disconnected (Disconnect button, firmware update) nothing reconnects by itself.
/// </summary>
public sealed class KeyboardService : IAsyncDisposable
{
    private static readonly TimeSpan PollInterval = TimeSpan.FromSeconds(5);
    // A status read is one small request and answer; battery levels change slowly.
    private static readonly TimeSpan StatusInterval = TimeSpan.FromMinutes(5);

    private readonly SemaphoreSlim _gate = new(1, 1);
    private readonly CancellationTokenSource _stop = new();
    private RpcClient? _client;
    private DateTime _nextStatus;
    private bool _autoPaused;
    private Task? _loop;

    public RpcClient? Client => _client;

    /// <summary>Battery levels in percent, only for the tray's bars (the firmware's percentage is a
    /// straight line from 3.45 V to 4.20 V); null while unknown (not connected, right half away).</summary>
    public int? LeftBattery { get; private set; }
    public int? RightBattery { get; private set; }
    /// <summary>Battery voltages in millivolts, what the app shows; null while unknown.</summary>
    public int? LeftMillivolts { get; private set; }
    public int? RightMillivolts { get; private set; }

    /// <summary>"3.92 V", or "-" while unknown.</summary>
    public static string Volts(int? millivolts) =>
        millivolts is int mv ? (mv / 1000.0).ToString("0.00", System.Globalization.CultureInfo.InvariantCulture) + " V" : "-";

    /// <summary>Connected, disconnected or new battery levels (raised on any thread).</summary>
    public event Action? Changed;
    /// <summary>A connection was made (also by the background loop); the client is in Client.</summary>
    public event Action<RpcClient>? Connected;
    /// <summary>The keyboard went away (not raised for a requested disconnect).</summary>
    public event Action? Lost;
    public event Action<Zmk.Studio.Notification>? NotificationReceived;

    public void Start() => _loop = Task.Run(LoopAsync);

    private async Task LoopAsync()
    {
        using var timer = new PeriodicTimer(PollInterval);
        try
        {
            do
            {
                try
                {
                    var client = _client;
                    if (client == null)
                    {
                        if (!_autoPaused) await TryAutoConnectAsync();
                    }
                    else if (DateTime.UtcNow >= _nextStatus)
                    {
                        await ReadStatusAsync(client);
                    }
                }
                catch (Exception e) when (e is not OperationCanceledException)
                {
                    // Next round.
                }
            }
            while (await timer.WaitForNextTickAsync(_stop.Token));
        }
        catch (OperationCanceledException)
        {
            // Shutting down.
        }
    }

    private async Task TryAutoConnectAsync()
    {
        await _gate.WaitAsync(_stop.Token);
        try
        {
            if (_client != null || _autoPaused) return;
            var client = await KeyboardConnector.TryConnectBluetoothAsync(_stop.Token);
            if (client != null)
            {
                AppLog.Write($"Connected in the background: {client.Description}");
                await AttachAsync(client);
            }
        }
        finally
        {
            _gate.Release();
        }
    }

    /// <summary>Connects as asked; an existing connection that fits (any for Auto) is kept.</summary>
    public async Task<RpcClient> ConnectAsync(ConnectionPreference preference)
    {
        await _gate.WaitAsync();
        try
        {
            _autoPaused = false;
            var current = _client;
            if (current != null && (preference == ConnectionPreference.Auto || current.IsBluetooth == (preference == ConnectionPreference.Bluetooth)))
            {
                return current;
            }
            await DetachAsync();
            var client = await KeyboardConnector.ConnectAsync(preference);
            AppLog.Write($"Connected ({preference}): {client.Description}");
            await AttachAsync(client);
            return client;
        }
        finally
        {
            _gate.Release();
        }
    }

    /// <summary>Lets go of the keyboard. <paramref name="pauseAuto"/>: and stays away until
    /// ConnectAsync or ResumeAuto (the window's Disconnect button, a firmware update).</summary>
    public async Task DisconnectAsync(bool pauseAuto)
    {
        await _gate.WaitAsync();
        try
        {
            if (pauseAuto) _autoPaused = true;
            AppLog.Write(pauseAuto ? "Disconnect (stays disconnected until asked)" : "Disconnect");
            await DetachAsync();
        }
        finally
        {
            _gate.Release();
        }
    }

    public void ResumeAuto() => _autoPaused = false;

    private async Task AttachAsync(RpcClient client)
    {
        client.Disconnected += () => OnLost(client);
        client.NotificationReceived += OnNotification;
        _client = client;
        Changed?.Invoke();
        Connected?.Invoke(client);
        await ReadStatusAsync(client);
    }

    private async Task DetachAsync()
    {
        var client = Interlocked.Exchange(ref _client, null);
        if (client == null) return;
        client.NotificationReceived -= OnNotification;
        LeftBattery = RightBattery = null;
        LeftMillivolts = RightMillivolts = null;
        Changed?.Invoke();
        await client.DisposeAsync();
    }

    private void OnLost(RpcClient client)
    {
        if (!ReferenceEquals(Interlocked.CompareExchange(ref _client, null, client), client)) return;
        AppLog.Write("The keyboard disconnected");
        client.NotificationReceived -= OnNotification;
        LeftBattery = RightBattery = null;
        LeftMillivolts = RightMillivolts = null;
        Changed?.Invoke();
        Lost?.Invoke();
        _ = client.DisposeAsync().AsTask();
    }

    private async Task ReadStatusAsync(RpcClient client)
    {
        _nextStatus = DateTime.UtcNow + StatusInterval;
        try
        {
            var status = await client.GetStatusAsync();
            SetBattery(status);
        }
        catch (Exception)
        {
            // Gone or busy: the disconnect event or the next round takes care of it.
        }
    }

    /// <summary>A status read by the window: its battery levels are as good as our own.</summary>
    public void OnStatus(Zmk.Device.Status status)
    {
        _nextStatus = DateTime.UtcNow + StatusInterval;
        SetBattery(status);
    }

    private void SetBattery(Zmk.Device.Status status)
    {
        int? left = status.Left is { BatteryPercent: > 0 } l ? (int)l.BatteryPercent : null;
        int? right = status.Right is { Connected: true, BatteryPercent: > 0 } r ? (int)r.BatteryPercent : null;
        int? leftMv = status.Left is { BatteryMillivolts: > 0 } lm ? (int)lm.BatteryMillivolts : null;
        int? rightMv = status.Right is { Connected: true, BatteryMillivolts: > 0 } rm ? (int)rm.BatteryMillivolts : null;
        if (left == LeftBattery && right == RightBattery && leftMv == LeftMillivolts && rightMv == RightMillivolts) return;
        LeftBattery = left;
        RightBattery = right;
        LeftMillivolts = leftMv;
        RightMillivolts = rightMv;
        AppLog.Write($"Battery (status): left {Volts(leftMv)}, right {Volts(rightMv)}");
        Changed?.Invoke();
    }

    private void OnNotification(Zmk.Studio.Notification notification)
    {
        if (notification.Live?.Battery is { } battery)
        {
            int? mv = battery.Millivolts > 0 ? (int)battery.Millivolts : null;
            if (battery.Right) { RightBattery = (int)battery.Percent; RightMillivolts = mv; }
            else { LeftBattery = (int)battery.Percent; LeftMillivolts = mv; }
            AppLog.Write($"Battery (event): {(battery.Right ? "right" : "left")} {Volts(mv)}");
            Changed?.Invoke();
        }
        NotificationReceived?.Invoke(notification);
    }

    public async ValueTask DisposeAsync()
    {
        _stop.Cancel();
        if (_loop != null)
        {
            try { await _loop; } catch (OperationCanceledException) { }
        }
        await DetachAsync();
    }
}

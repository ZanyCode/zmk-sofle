namespace SofleManager.Core;

public enum ConnectionPreference
{
    /// <summary>USB if the keyboard is plugged in, otherwise Bluetooth.</summary>
    Auto,
    Usb,
    Bluetooth,
}

/// <summary>Finds the keyboard and opens an RPC client to it.</summary>
public static class KeyboardConnector
{
    private static readonly TimeSpan ProbeTimeout = TimeSpan.FromSeconds(2);

    public static async Task<RpcClient> ConnectAsync(ConnectionPreference preference, CancellationToken cancellationToken = default)
    {
        var problems = new List<string>();

        if (preference is ConnectionPreference.Auto or ConnectionPreference.Usb)
        {
            foreach (var port in SerialRpcTransport.FindCandidatePorts())
            {
                var client = await TryAsync(() => Task.FromResult<IRpcTransport?>(SerialRpcTransport.Open(port)), problems, cancellationToken);
                if (client != null)
                {
                    return client;
                }
            }
            if (preference == ConnectionPreference.Usb)
            {
                throw new RpcException("No keyboard answered over USB." + Details(problems));
            }
        }

        var bleClient = await TryAsync(async () => await BleRpcTransport.OpenAsync(cancellationToken), problems, cancellationToken);
        if (bleClient != null)
        {
            return bleClient;
        }

        throw new RpcException("Keyboard not found over USB or Bluetooth. Is the left half on and paired with this PC?" + Details(problems));
    }

    /// <summary>For a background connection: the keyboard over Bluetooth if Windows is connected
    /// to it right now, else null (does not try to reach a keyboard that sleeps or is away).</summary>
    public static Task<RpcClient?> TryConnectBluetoothAsync(CancellationToken cancellationToken = default) =>
        TryAsync(async () => await BleRpcTransport.OpenAsync(cancellationToken, onlyConnected: true), [], cancellationToken);

    private static string Details(List<string> problems) =>
        problems.Count == 0 ? "" : Environment.NewLine + string.Join(Environment.NewLine, problems);

    // Opens a transport and checks that the keyboard answers on it.
    private static async Task<RpcClient?> TryAsync(Func<Task<IRpcTransport?>> open, List<string> problems, CancellationToken cancellationToken)
    {
        IRpcTransport? transport;
        try
        {
            transport = await open();
        }
        catch (Exception e) when (e is not OperationCanceledException)
        {
            problems.Add(e.Message);
            return null;
        }
        if (transport == null)
        {
            return null;
        }

        var client = new RpcClient(transport);
        try
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(ProbeTimeout);
            await client.GetInfoAsync(timeout.Token);
            return client;
        }
        catch (Exception e) when (e is RpcException or OperationCanceledException && !cancellationToken.IsCancellationRequested)
        {
            problems.Add($"{transport.Description}: {(e is OperationCanceledException ? "no answer" : e.Message)}");
            await client.DisposeAsync();
            return null;
        }
    }
}

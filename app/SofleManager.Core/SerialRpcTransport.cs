using System.IO.Ports;
using Microsoft.Win32;

namespace SofleManager.Core;

/// <summary>RPC over the keyboard's USB serial port (CDC ACM).</summary>
public sealed class SerialRpcTransport : IRpcTransport
{
    // ZMK's USB IDs (zmk/app/Kconfig: USB_DEVICE_VID/PID).
    private const string UsbDeviceKey = @"SYSTEM\CurrentControlSet\Enum\USB";
    private const string UsbIdPrefix = "VID_1D50&PID_615E";

    private readonly SerialPort _port;
    private readonly CancellationTokenSource _readLoopCts = new();
    private int _disconnected;

    public string Description { get; }

    public event Action<byte[]>? DataReceived;
    public event Action? Disconnected;

    private SerialRpcTransport(SerialPort port)
    {
        _port = port;
        Description = $"USB ({port.PortName})";
        _ = Task.Run(ReadLoop);
    }

    /// <summary>
    /// COM ports Windows has assigned to the keyboard's USB serial interface and that exist right
    /// now. The interface number varies with the firmware's USB configuration, so all are returned.
    /// </summary>
    public static IReadOnlyList<string> FindCandidatePorts()
    {
        var present = SerialPort.GetPortNames().ToHashSet(StringComparer.OrdinalIgnoreCase);
        var ports = new List<string>();
        using var usb = Registry.LocalMachine.OpenSubKey(UsbDeviceKey);
        if (usb == null)
        {
            return ports;
        }

        foreach (var deviceName in usb.GetSubKeyNames().Where(n => n.StartsWith(UsbIdPrefix, StringComparison.OrdinalIgnoreCase)))
        {
            using var device = usb.OpenSubKey(deviceName);
            foreach (var instanceName in device?.GetSubKeyNames() ?? [])
            {
                using var parameters = device!.OpenSubKey(instanceName + @"\Device Parameters");
                if (parameters?.GetValue("PortName") is string portName && present.Contains(portName))
                {
                    ports.Add(portName);
                }
            }
        }

        return ports;
    }

    public static SerialRpcTransport Open(string portName)
    {
        var port = new SerialPort(portName, 115200)
        {
            // The firmware only sends while DTR is set (a host has the port open).
            DtrEnable = true,
            RtsEnable = true,
            ReadTimeout = SerialPort.InfiniteTimeout,
            WriteTimeout = 2000,
        };
        port.Open();
        return new SerialRpcTransport(port);
    }

    private async Task ReadLoop()
    {
        var buffer = new byte[512];
        try
        {
            var stream = _port.BaseStream;
            while (!_readLoopCts.IsCancellationRequested)
            {
                int read = await stream.ReadAsync(buffer, _readLoopCts.Token);
                if (read <= 0)
                {
                    break;
                }
                DataReceived?.Invoke(buffer.AsSpan(0, read).ToArray());
            }
        }
        catch (Exception) when (!_readLoopCts.IsCancellationRequested)
        {
            // Unplugged or the port vanished.
        }
        catch (OperationCanceledException)
        {
        }
        RaiseDisconnected();
    }

    public async Task SendAsync(byte[] frame, CancellationToken cancellationToken)
    {
        try
        {
            await _port.BaseStream.WriteAsync(frame, cancellationToken);
            await _port.BaseStream.FlushAsync(cancellationToken);
        }
        catch (Exception e) when (e is IOException or InvalidOperationException)
        {
            RaiseDisconnected();
            throw new RpcException("The USB connection was lost.", e);
        }
    }

    private void RaiseDisconnected()
    {
        if (Interlocked.Exchange(ref _disconnected, 1) == 0)
        {
            Disconnected?.Invoke();
        }
    }

    public ValueTask DisposeAsync()
    {
        _readLoopCts.Cancel();
        try
        {
            _port.Close();
        }
        catch (IOException)
        {
        }
        _port.Dispose();
        return ValueTask.CompletedTask;
    }
}

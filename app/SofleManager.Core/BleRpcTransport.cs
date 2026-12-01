using System.Runtime.InteropServices.WindowsRuntime;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.GenericAttributeProfile;
using Windows.Devices.Enumeration;

namespace SofleManager.Core;

/// <summary>
/// RPC over Bluetooth: the keyboard's RPC characteristic on the connection Windows already has
/// (the keyboard is paired as a Bluetooth keyboard). Requests are written with response, replies
/// arrive as indications.
/// </summary>
public sealed class BleRpcTransport : IRpcTransport
{
    // zmk/app/src/studio/uuid.h
    public static readonly Guid ServiceUuid = Guid.Parse("00000000-0196-6107-c967-c5cfb1c2482a");
    public static readonly Guid RpcCharacteristicUuid = Guid.Parse("00000001-0196-6107-c967-c5cfb1c2482a");

    // ATT error the firmware returns while its receive buffer is full: retry shortly.
    private const byte AttInsufficientResources = 0x11;

    private readonly BluetoothLEDevice _device;
    private readonly GattDeviceService _service;
    private readonly GattCharacteristic _characteristic;
    private readonly GattSession _session;
    private readonly SemaphoreSlim _writeLock = new(1, 1);
    private int _disconnected;

    public string Description => $"Bluetooth ({_device.Name})";

    public event Action<byte[]>? DataReceived;
    public event Action? Disconnected;

    private BleRpcTransport(BluetoothLEDevice device, GattDeviceService service,
                            GattCharacteristic characteristic, GattSession session)
    {
        _device = device;
        _service = service;
        _characteristic = characteristic;
        _session = session;
        _characteristic.ValueChanged += OnValueChanged;
        _device.ConnectionStatusChanged += OnConnectionStatusChanged;
    }

    /// <summary>Opens the RPC characteristic of the first paired keyboard that has it.
    /// <paramref name="onlyConnected"/>: skip keyboards Windows is not connected to right now
    /// instead of trying to reach them (a check on this PC only, nothing goes over the air).</summary>
    public static async Task<BleRpcTransport?> OpenAsync(CancellationToken cancellationToken, bool onlyConnected = false)
    {
        string selector = BluetoothLEDevice.GetDeviceSelectorFromPairingState(true);
        var devices = await DeviceInformation.FindAllAsync(selector).AsTask(cancellationToken);

        foreach (var info in devices)
        {
            var device = await BluetoothLEDevice.FromIdAsync(info.Id).AsTask(cancellationToken);
            if (device == null)
            {
                continue;
            }
            if (onlyConnected && device.ConnectionStatus != BluetoothConnectionStatus.Connected)
            {
                device.Dispose();
                continue;
            }

            var transport = await TryOpenAsync(device, cancellationToken);
            if (transport != null)
            {
                return transport;
            }
            device.Dispose();
        }

        return null;
    }

    private static async Task<BleRpcTransport?> TryOpenAsync(BluetoothLEDevice device, CancellationToken cancellationToken)
    {
        // Cached first: cheap and works for paired devices that are not in range (fails later).
        var services = await device.GetGattServicesForUuidAsync(ServiceUuid, BluetoothCacheMode.Cached).AsTask(cancellationToken);
        if (services.Status != GattCommunicationStatus.Success || services.Services.Count == 0)
        {
            return null;
        }

        // The keyboard must be connected for anything else to work.
        if (device.ConnectionStatus != BluetoothConnectionStatus.Connected)
        {
            services = await device.GetGattServicesForUuidAsync(ServiceUuid, BluetoothCacheMode.Uncached).AsTask(cancellationToken);
            if (services.Status != GattCommunicationStatus.Success || services.Services.Count == 0)
            {
                return null;
            }
        }

        var service = services.Services[0];
        // Shared: the app (always connected, for its tray icon) and the sofle tool (update.ps1) use
        // the service at the same time. Without this Windows opens it exclusively for the first.
        var open = await service.OpenAsync(GattSharingMode.SharedReadAndWrite).AsTask(cancellationToken);
        if (open != GattOpenStatus.Success && open != GattOpenStatus.AlreadyOpened)
        {
            service.Dispose();
            throw new RpcException($"The keyboard's RPC service over Bluetooth is in use by another program ({open}).");
        }
        var session = await GattSession.FromDeviceIdAsync(device.BluetoothDeviceId).AsTask(cancellationToken);
        session.MaintainConnection = true;

        var characteristics = await service.GetCharacteristicsForUuidAsync(RpcCharacteristicUuid, BluetoothCacheMode.Uncached).AsTask(cancellationToken);
        if (characteristics.Status != GattCommunicationStatus.Success || characteristics.Characteristics.Count == 0)
        {
            session.Dispose();
            service.Dispose();
            return null;
        }

        var characteristic = characteristics.Characteristics[0];
        var transport = new BleRpcTransport(device, service, characteristic, session);

        var status = await characteristic.WriteClientCharacteristicConfigurationDescriptorAsync(
            GattClientCharacteristicConfigurationDescriptorValue.Indicate).AsTask(cancellationToken);
        if (status != GattCommunicationStatus.Success)
        {
            await transport.DisposeAsync();
            throw new RpcException($"Could not subscribe to the keyboard's replies over Bluetooth ({status}).");
        }

        return transport;
    }

    private void OnValueChanged(GattCharacteristic sender, GattValueChangedEventArgs args)
    {
        DataReceived?.Invoke(args.CharacteristicValue.ToArray());
    }

    private void OnConnectionStatusChanged(BluetoothLEDevice sender, object args)
    {
        if (sender.ConnectionStatus == BluetoothConnectionStatus.Disconnected &&
            Interlocked.Exchange(ref _disconnected, 1) == 0)
        {
            Disconnected?.Invoke();
        }
    }

    public async Task SendAsync(byte[] frame, CancellationToken cancellationToken)
    {
        // A write may not exceed one ATT packet (the firmware does not take long writes).
        int chunkSize = Math.Max(20, _session.MaxPduSize - 3);

        await _writeLock.WaitAsync(cancellationToken);
        try
        {
            for (int offset = 0; offset < frame.Length; offset += chunkSize)
            {
                var chunk = frame.AsSpan(offset, Math.Min(chunkSize, frame.Length - offset)).ToArray();
                await WriteChunkAsync(chunk, cancellationToken);
            }
        }
        finally
        {
            _writeLock.Release();
        }
    }

    private async Task WriteChunkAsync(byte[] chunk, CancellationToken cancellationToken)
    {
        var deadline = DateTime.UtcNow.AddSeconds(3);
        while (true)
        {
            var result = await _characteristic.WriteValueWithResultAsync(chunk.AsBuffer(), GattWriteOption.WriteWithResponse)
                .AsTask(cancellationToken);
            if (result.Status == GattCommunicationStatus.Success)
            {
                return;
            }

            bool busy = result.Status == GattCommunicationStatus.ProtocolError && result.ProtocolError == AttInsufficientResources;
            if (!busy || DateTime.UtcNow > deadline)
            {
                throw new RpcException($"Bluetooth write failed ({result.Status}{(result.ProtocolError is byte e ? $", ATT error 0x{e:X2}" : "")}).");
            }
            await Task.Delay(10, cancellationToken);
        }
    }

    public ValueTask DisposeAsync()
    {
        _characteristic.ValueChanged -= OnValueChanged;
        _device.ConnectionStatusChanged -= OnConnectionStatusChanged;
        _session.Dispose();
        _service.Dispose();
        _device.Dispose();
        return ValueTask.CompletedTask;
    }
}

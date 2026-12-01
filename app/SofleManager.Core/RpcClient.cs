using System.Collections.Concurrent;
using Google.Protobuf;
using Zmk.Studio;

namespace SofleManager.Core;

public sealed class RpcException : Exception
{
    public RpcException(string message, Exception? inner = null) : base(message, inner) { }
}

/// <summary>
/// Request/response over a transport: assigns request ids, matches responses and raises
/// notifications. One request at a time is enough for the firmware (it handles them in order).
/// </summary>
public sealed class RpcClient : IAsyncDisposable
{
    private static readonly TimeSpan RequestTimeout = TimeSpan.FromSeconds(5);

    private readonly IRpcTransport _transport;
    private readonly FrameDecoder _decoder = new();
    private readonly ConcurrentDictionary<uint, TaskCompletionSource<RequestResponse>> _pending = new();
    private readonly SemaphoreSlim _requestLock = new(1, 1);
    // Random start: another program (the sofle tool, a second app) may share the keyboard's
    // Bluetooth characteristic and then sees our replies too; distinct ids keep them apart.
    private uint _nextRequestId = (uint)Random.Shared.Next(1, int.MaxValue);

    public string Description => _transport.Description;

    public bool IsBluetooth => _transport is BleRpcTransport;

    /// <summary>Notifications the keyboard sends on its own (raised on a background thread).</summary>
    public event Action<Notification>? NotificationReceived;

    public event Action? Disconnected;

    public RpcClient(IRpcTransport transport)
    {
        _transport = transport;
        _decoder.FrameReceived += OnFrame;
        _transport.DataReceived += data => _decoder.Feed(data);
        _transport.Disconnected += OnDisconnected;
    }

    private void OnFrame(byte[] payload)
    {
        Response response;
        try
        {
            response = Response.Parser.ParseFrom(payload);
        }
        catch (InvalidProtocolBufferException)
        {
            return;
        }

        switch (response.TypeCase)
        {
            case Response.TypeOneofCase.RequestResponse:
                if (_pending.TryRemove(response.RequestResponse.RequestId, out var tcs))
                {
                    tcs.TrySetResult(response.RequestResponse);
                }
                break;
            case Response.TypeOneofCase.Notification:
                NotificationReceived?.Invoke(response.Notification);
                break;
        }
    }

    private void OnDisconnected()
    {
        foreach (var id in _pending.Keys)
        {
            if (_pending.TryRemove(id, out var tcs))
            {
                tcs.TrySetException(new RpcException("The keyboard disconnected."));
            }
        }
        Disconnected?.Invoke();
    }

    /// <summary>Requests that write or erase many settings records in flash (a reset after a
    /// round of changes took longer than 5 s) get more time.</summary>
    private static TimeSpan TimeoutFor(Request request) =>
        request.Core?.ResetSettings == true || request.Keymap?.SaveChanges == true ? SlowRequestTimeout : RequestTimeout;

    private static readonly TimeSpan SlowRequestTimeout = TimeSpan.FromSeconds(30);

    /// <summary>Sends a request and waits for its response; meta errors become exceptions.</summary>
    public async Task<RequestResponse> CallAsync(Request request, CancellationToken cancellationToken = default)
    {
        await _requestLock.WaitAsync(cancellationToken);
        try
        {
            request.RequestId = _nextRequestId++;
            var tcs = new TaskCompletionSource<RequestResponse>(TaskCreationOptions.RunContinuationsAsynchronously);
            _pending[request.RequestId] = tcs;

            await _transport.SendAsync(Framing.Encode(request.ToByteArray()), cancellationToken);

            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeoutFor(request));
            RequestResponse response;
            try
            {
                response = await tcs.Task.WaitAsync(timeout.Token);
            }
            catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
            {
                _pending.TryRemove(request.RequestId, out _);
                throw new RpcException("The keyboard did not answer.");
            }

            if (response.SubsystemCase == RequestResponse.SubsystemOneofCase.Meta &&
                response.Meta.ResponseTypeCase == Zmk.Meta.Response.ResponseTypeOneofCase.SimpleError)
            {
                throw new RpcException(response.Meta.SimpleError switch
                {
                    Zmk.Meta.ErrorConditions.RpcNotFound => "The keyboard's firmware does not know this request (update the firmware).",
                    Zmk.Meta.ErrorConditions.UnlockRequired => "The keyboard is locked.",
                    var other => $"The keyboard reported an error ({other}).",
                });
            }

            return response;
        }
        finally
        {
            _requestLock.Release();
        }
    }

    public async Task<Zmk.Device.Info> GetInfoAsync(CancellationToken cancellationToken = default)
    {
        var response = await CallAsync(new Request { Device = new Zmk.Device.Request { GetInfo = true } }, cancellationToken);
        return response.Device.GetInfo;
    }

    public async Task<Zmk.Device.Status> GetStatusAsync(CancellationToken cancellationToken = default)
    {
        var response = await CallAsync(new Request { Device = new Zmk.Device.Request { GetStatus = true } }, cancellationToken);
        return response.Device.GetStatus;
    }

    /// <summary>
    /// Reboots a half into its bootloader: the USB one (NICENANO drive) for a half plugged into
    /// this PC, otherwise Bluetooth update mode. Reset the right half first: it is reached
    /// through the left one.
    /// </summary>
    public async Task<Zmk.Device.UpdateModeResult> EnterUpdateModeAsync(Zmk.Device.Side side, bool usb, CancellationToken cancellationToken = default)
    {
        var request = new Zmk.Device.UpdateModeRequest { Side = side, Usb = usb };
        var response = await CallAsync(new Request { Device = new Zmk.Device.Request { EnterUpdateMode = request } }, cancellationToken);
        return response.Device.EnterUpdateMode;
    }

    public ValueTask DisposeAsync() => _transport.DisposeAsync();
}

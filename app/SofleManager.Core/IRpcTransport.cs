namespace SofleManager.Core;

/// <summary>A byte pipe to the keyboard's RPC endpoint.</summary>
public interface IRpcTransport : IAsyncDisposable
{
    /// <summary>"USB (COM11)" or "Bluetooth".</summary>
    string Description { get; }

    /// <summary>Raised with raw bytes as they arrive, on a background thread.</summary>
    event Action<byte[]>? DataReceived;

    /// <summary>Raised once when the connection is lost.</summary>
    event Action? Disconnected;

    /// <summary>Sends one framed message.</summary>
    Task SendAsync(byte[] frame, CancellationToken cancellationToken);
}

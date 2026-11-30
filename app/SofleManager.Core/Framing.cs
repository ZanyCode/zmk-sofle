namespace SofleManager.Core;

/// <summary>
/// Message framing shared with the firmware (zmk/app/src/studio/msg_framing.h): every message is
/// SOF, payload, EOF; payload bytes equal to SOF, ESC or EOF are preceded by ESC.
/// </summary>
public static class Framing
{
    public const byte Sof = 0xAB;
    public const byte Esc = 0xAC;
    public const byte Eof = 0xAD;

    public static byte[] Encode(ReadOnlySpan<byte> payload)
    {
        var frame = new List<byte>(payload.Length + 8) { Sof };
        foreach (var b in payload)
        {
            if (b is Sof or Esc or Eof)
            {
                frame.Add(Esc);
            }
            frame.Add(b);
        }
        frame.Add(Eof);
        return frame.ToArray();
    }
}

/// <summary>Reassembles frames from a byte stream; feed it whatever the transport delivers.</summary>
public sealed class FrameDecoder
{
    private enum State { Idle, InFrame, Escaped }

    private readonly List<byte> _payload = new();
    private State _state = State.Idle;

    public event Action<byte[]>? FrameReceived;

    public void Feed(ReadOnlySpan<byte> data)
    {
        foreach (var b in data)
        {
            switch (_state)
            {
                case State.Idle:
                    if (b == Framing.Sof)
                    {
                        _payload.Clear();
                        _state = State.InFrame;
                    }
                    break;
                case State.InFrame:
                    if (b == Framing.Esc)
                    {
                        _state = State.Escaped;
                    }
                    else if (b == Framing.Eof)
                    {
                        _state = State.Idle;
                        FrameReceived?.Invoke(_payload.ToArray());
                    }
                    else if (b == Framing.Sof)
                    {
                        // A frame the firmware gave up on; this one starts fresh.
                        _payload.Clear();
                    }
                    else
                    {
                        _payload.Add(b);
                    }
                    break;
                case State.Escaped:
                    _payload.Add(b);
                    _state = State.InFrame;
                    break;
            }
        }
    }

    public void Reset() => _state = State.Idle;
}

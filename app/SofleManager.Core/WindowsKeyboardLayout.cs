using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32;

namespace SofleManager.Core;

/// <summary>What one key types under a Windows keyboard layout, per modifier level.</summary>
/// <param name="Base">Without modifiers.</param>
/// <param name="Shift">With Shift.</param>
/// <param name="AltGr">With AltGr (Ctrl+Alt).</param>
/// <param name="ShiftAltGr">With Shift and AltGr.</param>
/// <param name="Dead">Levels (same order, as a bit mask 1/2/4/8) that are dead keys (accents).</param>
public sealed record KeyCharacters(string Base, string Shift, string AltGr, string ShiftAltGr, int Dead);

/// <summary>A keyboard layout's characters by HID keyboard usage (usage page 7).</summary>
public sealed record KeyboardLayoutInfo(string Id, string Name, bool HasAltGr, IReadOnlyDictionary<int, KeyCharacters> Keys);

/// <summary>
/// Reads which characters the active Windows keyboard layout (EurKEY, German, ...) puts on each
/// key: HID usage -> scan code -> virtual key (MapVirtualKeyEx) -> ToUnicodeEx per modifier level.
/// </summary>
public static class WindowsKeyboardLayout
{
    // HID keyboard usage -> PC scan code (set 1), for the keys whose character depends on the layout.
    private static readonly Dictionary<int, uint> ScanCodes = new()
    {
        [0x04] = 0x1E, [0x05] = 0x30, [0x06] = 0x2E, [0x07] = 0x20, [0x08] = 0x12, [0x09] = 0x21,
        [0x0A] = 0x22, [0x0B] = 0x23, [0x0C] = 0x17, [0x0D] = 0x24, [0x0E] = 0x25, [0x0F] = 0x26,
        [0x10] = 0x32, [0x11] = 0x31, [0x12] = 0x18, [0x13] = 0x19, [0x14] = 0x10, [0x15] = 0x13,
        [0x16] = 0x1F, [0x17] = 0x14, [0x18] = 0x16, [0x19] = 0x2F, [0x1A] = 0x11, [0x1B] = 0x2D,
        [0x1C] = 0x15, [0x1D] = 0x2C,
        [0x1E] = 0x02, [0x1F] = 0x03, [0x20] = 0x04, [0x21] = 0x05, [0x22] = 0x06, [0x23] = 0x07,
        [0x24] = 0x08, [0x25] = 0x09, [0x26] = 0x0A, [0x27] = 0x0B,
        [0x2D] = 0x0C, [0x2E] = 0x0D, [0x2F] = 0x1A, [0x30] = 0x1B, [0x31] = 0x2B, [0x32] = 0x2B,
        [0x33] = 0x27, [0x34] = 0x28, [0x35] = 0x29, [0x36] = 0x33, [0x37] = 0x34, [0x38] = 0x35,
        [0x64] = 0x56, [0x87] = 0x73, [0x89] = 0x7D,
    };

    private const byte Down = 0x80;
    private const int VkShift = 0x10, VkControl = 0x11, VkMenu = 0x12, VkLControl = 0xA2, VkRMenu = 0xA5;

    /// <summary>The layout of the window in front (normally this app's), as Windows uses it now.</summary>
    public static IntPtr Current()
    {
        uint thread = GetWindowThreadProcessId(GetForegroundWindow(), out _);
        return GetKeyboardLayout(thread);
    }

    public static KeyboardLayoutInfo Read(IntPtr hkl)
    {
        var keys = new Dictionary<int, KeyCharacters>();
        bool hasAltGr = false;
        foreach (var (usage, scan) in ScanCodes)
        {
            uint vk = MapVirtualKeyEx(scan, 3 /* MAPVK_VSC_TO_VK_EX */, hkl);
            if (vk == 0) continue;
            var (b, bd) = Type(vk, scan, hkl, shift: false, altGr: false);
            var (s, sd) = Type(vk, scan, hkl, shift: true, altGr: false);
            var (a, ad) = Type(vk, scan, hkl, shift: false, altGr: true);
            var (sa, sad) = Type(vk, scan, hkl, shift: true, altGr: true);
            if (a.Length > 0 || sa.Length > 0) hasAltGr = true;
            keys[usage] = new KeyCharacters(b, s, a, sa, (bd ? 1 : 0) | (sd ? 2 : 0) | (ad ? 4 : 0) | (sad ? 8 : 0));
        }
        return new KeyboardLayoutInfo(((ulong)hkl & 0xFFFFFFFF).ToString("x8"), Name(hkl), hasAltGr, keys);
    }

    private static (string Text, bool Dead) Type(uint vk, uint scan, IntPtr hkl, bool shift, bool altGr)
    {
        var state = new byte[256];
        if (shift) state[VkShift] = Down;
        if (altGr)
        {
            state[VkControl] = Down;
            state[VkLControl] = Down;
            state[VkMenu] = Down;
            state[VkRMenu] = Down;
        }
        var buffer = new StringBuilder(8);
        // Flag 4: do not change the keyboard state (no dead key left pending), Windows 10 1607+.
        int n = ToUnicodeEx(vk, scan, state, buffer, buffer.Capacity, 4, hkl);
        if (n < 0) return (buffer.Length > 0 ? buffer.ToString(0, 1) : "", true);
        if (n == 0) return ("", false);
        string text = buffer.ToString(0, n);
        // Control characters (Ctrl+Alt+key on layouts without AltGr) are not characters to show.
        return (text.All(char.IsControl) ? "" : text, false);
    }

    /// <summary>The layout's name as the Windows settings show it ("EurKEY (1.3)", "German").</summary>
    private static string Name(IntPtr hkl)
    {
        long value = (long)hkl;
        int lang = (int)(value & 0xFFFF);
        int device = (int)((value >> 16) & 0xFFFF);
        try
        {
            using var layouts = Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Control\Keyboard Layouts");
            if (layouts == null) return "Unknown layout";
            string? klid = null;
            if ((device & 0xF000) == 0xF000)
            {
                // A layout variant or a user-installed one: the high word names its "Layout Id".
                string layoutId = (device & 0x0FFF).ToString("x4");
                klid = layouts.GetSubKeyNames().FirstOrDefault(k =>
                    string.Equals(layouts.OpenSubKey(k)?.GetValue("Layout Id") as string, layoutId, StringComparison.OrdinalIgnoreCase));
            }
            else
            {
                klid = device.ToString("x8");
            }
            using var key = klid != null ? layouts.OpenSubKey(klid) : null;
            if (key == null) return $"Layout {lang:x4}";
            if (key.GetValue("Layout Display Name") is string display && display.StartsWith('@'))
            {
                var text = new StringBuilder(256);
                if (SHLoadIndirectString(display, text, text.Capacity, IntPtr.Zero) == 0) return text.ToString();
            }
            return key.GetValue("Layout Text") as string ?? $"Layout {lang:x4}";
        }
        catch (Exception)
        {
            return $"Layout {lang:x4}";
        }
    }

    [DllImport("user32.dll")]
    private static extern IntPtr GetForegroundWindow();

    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint processId);

    [DllImport("user32.dll")]
    private static extern IntPtr GetKeyboardLayout(uint threadId);

    [DllImport("user32.dll")]
    private static extern uint MapVirtualKeyEx(uint code, uint mapType, IntPtr hkl);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int ToUnicodeEx(uint virtualKey, uint scanCode, byte[] keyState, StringBuilder buffer,
        int bufferSize, uint flags, IntPtr hkl);

    [DllImport("shlwapi.dll", CharSet = CharSet.Unicode)]
    private static extern int SHLoadIndirectString(string source, StringBuilder output, int outputSize, IntPtr reserved);
}

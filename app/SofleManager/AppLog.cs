using System.IO;

namespace SofleManager;

/// <summary>A small log of the background connection (connects, losses, battery levels):
/// %LOCALAPPDATA%\zmk-sofle\logs\app.log, started over when it passes 1 MB.</summary>
public static class AppLog
{
    private static readonly object Lock = new();
    public static readonly string Path = System.IO.Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "zmk-sofle", "logs", "app.log");

    public static void Write(string message)
    {
        try
        {
            lock (Lock)
            {
                Directory.CreateDirectory(System.IO.Path.GetDirectoryName(Path)!);
                var file = new FileInfo(Path);
                if (file.Exists && file.Length > 1_000_000) file.Delete();
                File.AppendAllText(Path, $"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff} [{Environment.ProcessId}] {message}{Environment.NewLine}");
            }
        }
        catch (IOException)
        {
            // Logging must never get in the way.
        }
    }
}

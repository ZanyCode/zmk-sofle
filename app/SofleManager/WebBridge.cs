using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Windows.Threading;
using Google.Protobuf;
using Microsoft.Web.WebView2.Wpf;
using SofleManager.Core;

namespace SofleManager;

/// <summary>
/// The web UI's way to the keyboard (counterpart: app/web/src/lib/host.ts).
///   web -> host  { id, method, params }
///   host -> web  { id, result } | { id, error } | { event, data }
/// Methods: connect { preference: auto|usb|bluetooth } -> { description }; disconnect;
/// rpc { request: zmk.studio.Request as protobuf JSON } -> zmk.studio.RequestResponse as JSON;
/// keyboardLayout -> KeyboardLayoutInfo (characters of the active Windows layout by HID usage);
/// readKeymapFile -> { path, text } (the repo's config/*.keymap, for Export);
/// writeKeymapFile { text } -> { path } (writes that same file);
/// readConfFile / writeConfFile: the same for config/*.conf (device settings export).
/// firmwareInfo -> { repo, head, left, right } (the checkout's commit, the firmware files' times);
/// startUpdate { build, half: both|left|right, bluetooth } runs scripts/build.ps1 (optional) and
/// scripts/update.ps1 after letting go of the keyboard; cancelUpdate stops them.
/// Events: disconnected { reason }; notification (zmk.studio.Notification as JSON);
/// keyboardLayoutChanged (KeyboardLayoutInfo); updateStep { step }; updateOutput { line };
/// updateDone { ok, cancelled, error }.
/// </summary>
public sealed class WebBridge(WebView2 webView, Dispatcher dispatcher) : IAsyncDisposable
{
    private static readonly JsonFormatter Formatter = new(JsonFormatter.Settings.Default.WithFormatDefaultValues(true));

    private RpcClient? _client;

    public void OnMessage(string json)
    {
        _ = HandleAsync(json);
    }

    private async Task HandleAsync(string json)
    {
        long id = 0;
        try
        {
            using var doc = JsonDocument.Parse(json);
            var root = doc.RootElement;
            id = root.GetProperty("id").GetInt64();
            string method = root.GetProperty("method").GetString() ?? "";
            root.TryGetProperty("params", out var parameters);

            string? result = method switch
            {
                "connect" => await ConnectAsync(parameters),
                "disconnect" => await DisconnectAsync(),
                "rpc" => await RpcAsync(parameters),
                "keyboardLayout" => KeyboardLayoutJson(WindowsKeyboardLayout.Current()),
                "readKeymapFile" => ReadKeymapFile(),
                "writeKeymapFile" => WriteKeymapFile(parameters),
                "readConfFile" => ReadConfigFile(".conf"),
                "writeConfFile" => WriteConfigFile(".conf", parameters),
                "firmwareInfo" => await FirmwareInfoAsync(),
                "startUpdate" => await StartUpdateAsync(parameters),
                "cancelUpdate" => CancelUpdate(),
                _ => throw new RpcException($"Unknown method '{method}'."),
            };
            Post(writer =>
            {
                writer.WriteNumber("id", id);
                writer.WritePropertyName("result");
                if (result == null) writer.WriteNullValue();
                else writer.WriteRawValue(result);
            });
        }
        catch (Exception e)
        {
            Post(writer =>
            {
                writer.WriteNumber("id", id);
                writer.WriteString("error", e.Message);
            });
        }
    }

    private async Task<string?> ConnectAsync(JsonElement parameters)
    {
        string preference = parameters.ValueKind == JsonValueKind.Object && parameters.TryGetProperty("preference", out var p)
            ? p.GetString() ?? "auto" : "auto";
        var connection = preference switch
        {
            "usb" => ConnectionPreference.Usb,
            "bluetooth" => ConnectionPreference.Bluetooth,
            _ => ConnectionPreference.Auto,
        };

        await DisconnectAsync();
        var client = await KeyboardConnector.ConnectAsync(connection);
        client.Disconnected += () => OnDisconnected(client);
        client.NotificationReceived += n => PostEvent("notification", Formatter.Format(n));
        _client = client;

        return JsonSerializer.Serialize(new { description = client.Description });
    }

    private void OnDisconnected(RpcClient client)
    {
        if (ReferenceEquals(_client, client))
        {
            _client = null;
            PostEvent("disconnected", JsonSerializer.Serialize(new { reason = "The keyboard disconnected." }));
        }
    }

    private async Task<string?> DisconnectAsync()
    {
        var client = _client;
        _client = null;
        if (client != null)
        {
            await client.DisposeAsync();
        }
        return null;
    }

    private async Task<string?> RpcAsync(JsonElement parameters)
    {
        var client = _client ?? throw new RpcException("Not connected.");
        var request = JsonParser.Default.Parse<Zmk.Studio.Request>(parameters.GetProperty("request").GetRawText());
        var response = await client.CallAsync(request);
        return Formatter.Format(response);
    }

    /// <summary>The keymap file of the repo the app runs from (found upwards from the app and the
    /// working directory: a folder with build.yaml and config/*.keymap).</summary>
    private static string FindKeymapFile() => FindConfigFile(".keymap");

    /// <summary>The zmk-sofle checkout the app runs from (found upwards from the app and the
    /// working directory: a folder with build.yaml and config/).</summary>
    private static string? FindRepo()
    {
        foreach (var start in new[] { AppContext.BaseDirectory, Environment.CurrentDirectory })
        {
            for (var dir = new DirectoryInfo(start); dir != null; dir = dir.Parent)
            {
                if (File.Exists(Path.Combine(dir.FullName, "build.yaml")) && Directory.Exists(Path.Combine(dir.FullName, "config")))
                    return dir.FullName;
            }
        }
        return null;
    }

    /// <summary>config/eyelash_sofle&lt;extension&gt; (else the first config/*&lt;extension&gt;) of the repo
    /// the app runs from.</summary>
    private static string FindConfigFile(string extension)
    {
        var repo = FindRepo();
        if (repo != null)
        {
            var files = Directory.GetFiles(Path.Combine(repo, "config"), "*" + extension);
            var file = files.FirstOrDefault(f => Path.GetFileName(f) == "eyelash_sofle" + extension) ?? files.FirstOrDefault();
            if (file != null) return file;
        }
        throw new RpcException($"No {extension} file found: the app must run from the zmk-sofle repo (config/*{extension} next to build.yaml).");
    }

    // ---- Firmware update: scripts/build.ps1 and scripts/update.ps1, output streamed to the UI ----

    private Process? _update;
    private bool _updateRunning;
    private bool _updateCancelled;

    private static async Task<string?> FirmwareInfoAsync()
    {
        var repo = FindRepo() ?? throw new RpcException("The app must run from the zmk-sofle repo to update the firmware.");
        string? head = null;
        try
        {
            var git = Process.Start(new ProcessStartInfo("git", "rev-parse --short=12 HEAD")
                { WorkingDirectory = repo, RedirectStandardOutput = true, UseShellExecute = false, CreateNoWindow = true });
            if (git != null)
            {
                head = (await git.StandardOutput.ReadToEndAsync()).Trim();
                await git.WaitForExitAsync();
                if (git.ExitCode != 0) head = null;
            }
        }
        catch (System.ComponentModel.Win32Exception)
        {
            // No git on PATH.
        }
        DateTime? Built(string name)
        {
            var path = Path.Combine(repo, "firmware", name);
            return File.Exists(path) ? File.GetLastWriteTime(path) : null;
        }
        return JsonSerializer.Serialize(new
        {
            repo,
            head,
            left = Built("eyelash_sofle_studio_leftt.zip"),
            right = Built("eyelash_sofle_right-zmk.zip"),
        }, CamelCase);
    }

    private async Task<string?> StartUpdateAsync(JsonElement parameters)
    {
        if (_updateRunning) throw new RpcException("An update is already running.");
        var repo = FindRepo() ?? throw new RpcException("The app must run from the zmk-sofle repo to update the firmware.");
        bool build = parameters.TryGetProperty("build", out var b) && b.GetBoolean();
        bool bluetooth = parameters.TryGetProperty("bluetooth", out var bt) && bt.GetBoolean();
        string half = parameters.TryGetProperty("half", out var h) ? h.GetString() ?? "both" : "both";
        if (half is not ("both" or "left" or "right")) throw new RpcException($"Unknown half '{half}'.");

        _updateRunning = true;
        _updateCancelled = false;
        try
        {
            // The scripts talk to the keyboard themselves (serial port or Bluetooth): let go of it.
            await DisconnectAsync();
        }
        catch
        {
            _updateRunning = false;
            throw;
        }

        var steps = new List<(string Name, string Script, string Args)>();
        if (build) steps.Add(("Build", "build.ps1", half == "left" ? "-Target studio_leftt" : half == "right" ? "-Target right" : ""));
        steps.Add(("Update", "update.ps1", $"-Half {half}{(bluetooth ? " -ForceBluetooth" : "")}"));
        _ = Task.Run(() => RunUpdateAsync(repo, steps));
        return null;
    }

    private async Task RunUpdateAsync(string repo, List<(string Name, string Script, string Args)> steps)
    {
        string? error = null;
        try
        {
            foreach (var (name, script, args) in steps)
            {
                if (_updateCancelled) break;
                PostEvent("updateStep", JsonSerializer.Serialize(new { step = name }));
                var path = Path.Combine(repo, "scripts", script);
                var psi = new ProcessStartInfo("powershell.exe",
                    $"-NoProfile -ExecutionPolicy Bypass -Command \"[Console]::OutputEncoding = [Text.Encoding]::UTF8; & '{path}' {args}\"")
                {
                    WorkingDirectory = repo,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    StandardOutputEncoding = Encoding.UTF8,
                    StandardErrorEncoding = Encoding.UTF8,
                    UseShellExecute = false,
                    CreateNoWindow = true,
                };
                using var process = new Process { StartInfo = psi };
                process.OutputDataReceived += (_, e) => { if (e.Data != null) PostLine(e.Data); };
                process.ErrorDataReceived += (_, e) => { if (e.Data != null) PostLine(e.Data); };
                process.Start();
                _update = process;
                process.BeginOutputReadLine();
                process.BeginErrorReadLine();
                await process.WaitForExitAsync();
                if (_updateCancelled) break;
                if (process.ExitCode != 0)
                {
                    error = $"{name} failed (exit code {process.ExitCode}).";
                    break;
                }
            }
        }
        catch (Exception e)
        {
            error = e.Message;
        }
        finally
        {
            _update = null;
            _updateRunning = false;
        }
        PostEvent("updateDone", JsonSerializer.Serialize(new { ok = error == null && !_updateCancelled, cancelled = _updateCancelled, error }));
    }

    private void PostLine(string line) => PostEvent("updateOutput", JsonSerializer.Serialize(new { line }));

    private string? CancelUpdate()
    {
        if (!_updateRunning) return null;
        _updateCancelled = true;
        var process = _update;
        if (process == null) return null;
        try
        {
            process.Kill(entireProcessTree: true);
        }
        catch (InvalidOperationException)
        {
            // Already exited.
        }
        return null;
    }

    private static string ReadConfigFile(string extension)
    {
        var path = FindConfigFile(extension);
        return JsonSerializer.Serialize(new { path, text = File.ReadAllText(path) });
    }

    private static string WriteConfigFile(string extension, JsonElement parameters)
    {
        var path = FindConfigFile(extension);
        string text = parameters.GetProperty("text").GetString() ?? throw new RpcException("No text.");
        File.WriteAllText(path, text, new UTF8Encoding(false));
        return JsonSerializer.Serialize(new { path });
    }

    private static string ReadKeymapFile()
    {
        var path = FindKeymapFile();
        return JsonSerializer.Serialize(new { path, text = File.ReadAllText(path) });
    }

    private static string WriteKeymapFile(JsonElement parameters)
    {
        var path = FindKeymapFile();
        string text = parameters.GetProperty("text").GetString() ?? throw new RpcException("No text.");
        File.WriteAllText(path, text, new UTF8Encoding(false));
        return JsonSerializer.Serialize(new { path });
    }

    private static readonly JsonSerializerOptions CamelCase = new(JsonSerializerDefaults.Web);

    private IntPtr _layout;

    private string KeyboardLayoutJson(IntPtr hkl)
    {
        _layout = hkl;
        return JsonSerializer.Serialize(WindowsKeyboardLayout.Read(hkl), CamelCase);
    }

    /// <summary>Called regularly on the UI thread: tells the web UI when Windows switched layouts.</summary>
    public void CheckKeyboardLayout()
    {
        var hkl = WindowsKeyboardLayout.Current();
        if (_layout != IntPtr.Zero && hkl != IntPtr.Zero && hkl != _layout)
        {
            PostEvent("keyboardLayoutChanged", KeyboardLayoutJson(hkl));
        }
    }

    private void PostEvent(string name, string dataJson) => Post(writer =>
    {
        writer.WriteString("event", name);
        writer.WritePropertyName("data");
        writer.WriteRawValue(dataJson);
    });

    // Builds { ... } and posts it on the UI thread (WebView2 calls must come from there).
    private void Post(Action<Utf8JsonWriter> write)
    {
        using var stream = new MemoryStream();
        using (var writer = new Utf8JsonWriter(stream))
        {
            writer.WriteStartObject();
            write(writer);
            writer.WriteEndObject();
        }
        string json = Encoding.UTF8.GetString(stream.ToArray());
        dispatcher.InvokeAsync(() => webView.CoreWebView2?.PostWebMessageAsJson(json));
    }

    public async ValueTask DisposeAsync() => await DisconnectAsync();
}

using SofleManager.Core;

// sofle [info [--json]|status|keymap|live|selftest|chars [--json]|update-mode left|right [--to-usb]] [--usb|--ble]
var command = args.FirstOrDefault(a => !a.StartsWith("--")) ?? "info";
if (command == "chars")
{
    var chars = WindowsKeyboardLayout.Read(WindowsKeyboardLayout.Current());
    if (args.Contains("--json")) Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(chars, new System.Text.Json.JsonSerializerOptions(System.Text.Json.JsonSerializerDefaults.Web)));
    else PrintChars(chars);
    return 0;
}
var preference = args.Contains("--usb") ? ConnectionPreference.Usb
    : args.Contains("--ble") ? ConnectionPreference.Bluetooth
    : ConnectionPreference.Auto;

try
{
    await using var client = await KeyboardConnector.ConnectAsync(preference);
    Console.WriteLine($"Connected: {client.Description}");

    switch (command)
    {
        case "info":
            var info = await client.GetInfoAsync();
            if (args.Contains("--json")) Console.WriteLine(Google.Protobuf.JsonFormatter.Default.Format(info));
            else PrintInfo(info);
            break;
        case "update-mode":
            return await EnterUpdateMode(client, args);
        case "status":
            PrintStatus(await client.GetStatusAsync());
            break;
        case "keymap":
            await PrintKeymap(client);
            break;
        case "live":
            await PrintLive(client);
            break;
        case "selftest":
            return await SelfTest(client);
        default:
            Console.Error.WriteLine($"Unknown command '{command}'. Use info, status, keymap, live, selftest, chars or update-mode.");
            return 2;
    }
    return 0;
}
catch (RpcException e)
{
    Console.Error.WriteLine(e.Message);
    return 1;
}

// Exit codes for scripts/update.ps1: 0 the half reboots into update mode, 4 right half not
// connected to the left one, 5 firmware without the command or the reset behavior, 1 anything else.
static async Task<int> EnterUpdateMode(RpcClient client, string[] args)
{
    var half = args.Where(a => !a.StartsWith("--")).Skip(1).FirstOrDefault();
    if (half is not ("left" or "right"))
    {
        Console.Error.WriteLine("Usage: sofle update-mode left|right [--to-usb]   (--to-usb: USB bootloader drive instead of Bluetooth)");
        return 2;
    }
    var side = half == "left" ? Zmk.Device.Side.Left : Zmk.Device.Side.Right;
    var result = await client.EnterUpdateModeAsync(side, args.Contains("--to-usb"));
    switch (result)
    {
        case Zmk.Device.UpdateModeResult.UpdateModeOk:
            Console.WriteLine($"The {half} half restarts into {(args.Contains("--to-usb") ? "the USB bootloader" : "Bluetooth update mode")}.");
            return 0;
        case Zmk.Device.UpdateModeResult.UpdateModeNotConnected:
            Console.Error.WriteLine("The right half is not connected to the left one (off or asleep: press a key on it).");
            return 4;
        case Zmk.Device.UpdateModeResult.UpdateModeNotSupported:
            Console.Error.WriteLine("The keyboard's firmware cannot do this (no &ble_dfu reset behavior).");
            return 5;
        default:
            Console.Error.WriteLine($"The keyboard could not start update mode ({result}).");
            return 1;
    }
}

static void PrintInfo(Zmk.Device.Info info)
{
    Console.WriteLine($"Name:        {info.Name}");
    Console.WriteLine($"Serial:      {Convert.ToHexString(info.SerialNumber.ToByteArray())}");
    Console.WriteLine($"Protocol:    {info.ProtocolVersion}");
    Console.WriteLine($"Left half:   ZMK {info.Left?.ZmkVersion}, commit {Show(info.Left?.Commit)}");
    Console.WriteLine($"Right half:  commit {(info.Right == null ? "(not connected yet)" : Show(info.Right.Commit))}");
}

static void PrintStatus(Zmk.Device.Status status)
{
    Console.WriteLine($"Left half:   battery {status.Left?.BatteryPercent}%");
    Console.WriteLine(status.Right?.Connected == true
        ? $"Right half:  connected, battery {status.Right.BatteryPercent}%"
        : "Right half:  not connected");
    Console.WriteLine($"Output:      {status.Output}, Bluetooth profile {status.BleProfile + 1} ({(status.BleProfileConnected ? "connected" : "not connected")})");
    Console.WriteLine($"USB power:   {(status.UsbPowered ? "yes" : "no")}");
}

static string Show(string? value) => string.IsNullOrEmpty(value) ? "(unknown)" : value;

static void PrintChars(KeyboardLayoutInfo layout)
{
    Console.WriteLine($"Windows layout: {layout.Name} ({layout.Id}), AltGr: {(layout.HasAltGr ? "yes" : "no")}");
    foreach (var (usage, c) in layout.Keys.OrderBy(k => k.Key))
    {
        Console.WriteLine($"  0x{usage:x2}  {c.Base,-3} {c.Shift,-3} {c.AltGr,-3} {c.ShiftAltGr,-3}{(c.Dead != 0 ? $" dead:{c.Dead}" : "")}");
    }
}

static async Task<Dictionary<int, Zmk.Behaviors.GetBehaviorDetailsResponse>> ReadBehaviors(RpcClient client)
{
    var ids = (await client.CallAsync(new Zmk.Studio.Request
        { Behaviors = new Zmk.Behaviors.Request { ListAllBehaviors = true } })).Behaviors.ListAllBehaviors.Behaviors;
    var result = new Dictionary<int, Zmk.Behaviors.GetBehaviorDetailsResponse>();
    foreach (var id in ids)
    {
        var details = (await client.CallAsync(new Zmk.Studio.Request
        {
            Behaviors = new Zmk.Behaviors.Request { GetBehaviorDetails = new Zmk.Behaviors.GetBehaviorDetailsRequest { BehaviorId = id } },
        })).Behaviors.GetBehaviorDetails;
        result[(int)id] = details;
    }
    return result;
}

static async Task PrintKeymap(RpcClient client)
{
    var layouts = (await client.CallAsync(new Zmk.Studio.Request
        { Keymap = new Zmk.Keymap.Request { GetPhysicalLayouts = true } })).Keymap.GetPhysicalLayouts;
    var layout = layouts.Layouts[(int)layouts.ActiveLayoutIndex];
    Console.WriteLine($"Physical layout: {layout.Name}, {layout.Keys.Count} keys");

    var behaviors = await ReadBehaviors(client);
    Console.WriteLine($"Behaviors ({behaviors.Count}):");
    foreach (var b in behaviors.Values.OrderBy(b => b.Type).ThenBy(b => b.Label))
    {
        Console.WriteLine($"  {b.Id,3}  &{b.Label,-12} {b.Type,-28} {b.DisplayName}");
    }

    var keymap = (await client.CallAsync(new Zmk.Studio.Request { Keymap = new Zmk.Keymap.Request { GetKeymap = true } })).Keymap.GetKeymap;
    foreach (var layer in keymap.Layers)
    {
        Console.WriteLine($"Layer id {layer.Id} \"{layer.Name}\":");
        var cells = layer.Bindings.Select(b =>
        {
            string label = behaviors.TryGetValue(b.BehaviorId, out var d) && d.Label.Length > 0 ? d.Label : $"#{b.BehaviorId}";
            return $"&{label} {b.Param1:x} {b.Param2:x}".TrimEnd(' ', '0').Trim();
        }).ToList();
        for (int i = 0; i < cells.Count; i += 13)
        {
            Console.WriteLine("  " + string.Join(" | ", cells.Skip(i).Take(13)));
        }
    }
}

static async Task PrintLive(RpcClient client)
{
    client.NotificationReceived += n =>
    {
        if (n.Live != null) Console.WriteLine($"{DateTime.Now:HH:mm:ss.fff}  {n.Live}");
    };
    var state = (await client.CallAsync(new Zmk.Studio.Request { Live = new Zmk.Live.Request { Subscribe = true } })).Live.Subscribe;
    Console.WriteLine($"Active layers 0x{state.ActiveLayers:x}. Type on the keyboard; Enter here stops.");
    await Task.Run(Console.ReadLine);
    await client.CallAsync(new Zmk.Studio.Request { Live = new Zmk.Live.Request { Subscribe = false } });
}

// Runs every request once and checks the answers make sense.
static async Task<int> SelfTest(RpcClient client)
{
    int failures = 0;
    async Task Check(string name, Func<Task<string?>> test)
    {
        try
        {
            var problem = await test();
            Console.WriteLine(problem == null ? $"ok    {name}" : $"FAIL  {name}: {problem}");
            failures += problem == null ? 0 : 1;
        }
        catch (Exception e)
        {
            Console.WriteLine($"FAIL  {name}: {e.Message}");
            failures++;
        }
    }

    await Check("device.get_info", async () =>
    {
        var info = await client.GetInfoAsync();
        if (info.ProtocolVersion != 1) return $"protocol version {info.ProtocolVersion}";
        if (string.IsNullOrEmpty(info.Name)) return "no name";
        if (string.IsNullOrEmpty(info.Left?.Commit)) return "no commit for the left half";
        return null;
    });
    await Check("device.get_status", async () =>
    {
        var status = await client.GetStatusAsync();
        if (status.Left == null || status.Left.BatteryPercent is 0 or > 100) return $"left battery {status.Left?.BatteryPercent}";
        if (status.Right?.Connected == true && status.Right.BatteryPercent is 0 or > 100) return $"right battery {status.Right.BatteryPercent}";
        return null;
    });
    await Check("20 requests in a row", async () =>
    {
        for (int i = 0; i < 20; i++)
        {
            await client.GetStatusAsync();
        }
        return null;
    });
    await Check("core.get_device_info (old subsystem still answers)", async () =>
    {
        var response = await client.CallAsync(new Zmk.Studio.Request { Core = new Zmk.Core.Request { GetDeviceInfo = true } });
        return string.IsNullOrEmpty(response.Core?.GetDeviceInfo?.Name) ? "no name" : null;
    });

    await Check("keymap.get_physical_layouts (64 keys)", async () =>
    {
        var layouts = (await client.CallAsync(new Zmk.Studio.Request
            { Keymap = new Zmk.Keymap.Request { GetPhysicalLayouts = true } })).Keymap.GetPhysicalLayouts;
        int keys = layouts.Layouts[(int)layouts.ActiveLayoutIndex].Keys.Count;
        return keys == 64 ? null : $"{keys} keys";
    });
    await Check("behaviors: every behavior has a type, hm_l is a hold-tap", async () =>
    {
        var behaviors = await ReadBehaviors(client);
        var untyped = behaviors.Values.Where(b => b.Type.Length == 0).Select(b => b.DisplayName).ToList();
        if (untyped.Count > 0) return "no type: " + string.Join(", ", untyped);
        var hm = behaviors.Values.FirstOrDefault(b => b.Label == "hm_l");
        return hm?.Type == "behavior-hold-tap" ? null : $"hm_l is {hm?.Type ?? "missing"}";
    });
    await Check("keymap.get_keymap (5 layers of 64 bindings)", async () =>
    {
        var keymap = (await client.CallAsync(new Zmk.Studio.Request { Keymap = new Zmk.Keymap.Request { GetKeymap = true } })).Keymap.GetKeymap;
        if (keymap.Layers.Count < 5) return $"{keymap.Layers.Count} layers";
        var wrong = keymap.Layers.FirstOrDefault(l => l.Bindings.Count != 64);
        return wrong == null ? null : $"layer {wrong.Id} has {wrong.Bindings.Count} bindings";
    });
    await Check("live.subscribe on and off (base layer active)", async () =>
    {
        var on = (await client.CallAsync(new Zmk.Studio.Request { Live = new Zmk.Live.Request { Subscribe = true } })).Live.Subscribe;
        await client.CallAsync(new Zmk.Studio.Request { Live = new Zmk.Live.Request { Subscribe = false } });
        return (on.ActiveLayers & 1) == 1 ? null : $"active layers 0x{on.ActiveLayers:x}";
    });

    Console.WriteLine(failures == 0 ? "All checks passed." : $"{failures} check(s) failed.");
    return failures == 0 ? 0 : 1;
}

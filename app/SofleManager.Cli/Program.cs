using SofleManager.Core;

// sofle [info [--json]|status|keymap [--json]|live|selftest|behavior <label> ...|combos ...|settings ...|snapshot <file>|test-changes|reset|chars [--json]|update-mode left|right [--to-usb]] [--usb|--ble]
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
            if (args.Contains("--json")) await PrintKeymapJson(client);
            else await PrintKeymap(client);
            break;
        case "live":
            await PrintLive(client);
            break;
        case "selftest":
            return await SelfTest(client);
        case "combos":
            return await CombosCommand(client, args);
        case "settings":
            return await SettingsCommand(client, args);
        case "behavior":
            return await BehaviorCommand(client, args);
        case "snapshot":
            return await WriteSnapshot(client, args);
        case "test-changes":
            return await TestChanges(client);
        case "reset":
            return await ResetSettings(client);
        default:
            Console.Error.WriteLine($"Unknown command '{command}'. Use info, status, keymap, live, selftest, behavior, combos, settings, snapshot, test-changes, reset, chars or update-mode.");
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

// sofle behavior <label> [--set <BehaviorConfig as JSON> | --defaults] [--save]
// Shows a behavior's settings as JSON; --set / --defaults changes them live, --save stores all
// unsaved changes (keymap and behaviors) on the keyboard.
static async Task<int> BehaviorCommand(RpcClient client, string[] args)
{
    var label = args.Skip(1).FirstOrDefault(a => !a.StartsWith("--"));
    if (label == null)
    {
        Console.Error.WriteLine("Usage: sofle behavior <label> [--set <json> | --defaults] [--save]");
        return 2;
    }
    var behavior = (await ReadBehaviors(client)).Values.FirstOrDefault(b => b.Label == label || b.Name == label);
    if (behavior == null || !behavior.Configurable)
    {
        Console.Error.WriteLine(behavior == null ? $"No behavior '{label}'." : $"'{label}' has no settings.");
        return 1;
    }
    async Task<Zmk.Behaviors.Response> Call(Zmk.Behaviors.Request r) =>
        (await client.CallAsync(new Zmk.Studio.Request { Behaviors = r })).Behaviors;
    async Task<Zmk.Behaviors.BehaviorConfig> Get(bool defaults) => (await Call(new Zmk.Behaviors.Request
        { GetConfig = new Zmk.Behaviors.GetBehaviorConfigRequest { BehaviorId = behavior.Id, Defaults = defaults } })).GetConfig;

    var json = Array.IndexOf(args, "--set") is var i and >= 0 && i + 1 < args.Length ? args[i + 1] : null;
    var config = json != null ? Zmk.Behaviors.BehaviorConfig.Parser.ParseJson(json)
        : args.Contains("--defaults") ? await Get(true) : null;
    if (config != null)
    {
        var result = (await Call(new Zmk.Behaviors.Request
            { SetConfig = new Zmk.Behaviors.SetBehaviorConfigRequest { BehaviorId = behavior.Id, Config = config } })).SetConfig;
        if (result != Zmk.Behaviors.SetBehaviorConfigResult.SetBehaviorConfigOk)
        {
            Console.Error.WriteLine($"Refused: {result}");
            return 1;
        }
    }
    if (args.Contains("--save"))
    {
        var save = (await client.CallAsync(new Zmk.Studio.Request { Keymap = new Zmk.Keymap.Request { SaveChanges = true } })).Keymap.SaveChanges;
        if (save.ResultCase != Zmk.Keymap.SaveChangesResponse.ResultOneofCase.Ok)
        {
            Console.Error.WriteLine($"Save failed: {save}");
            return 1;
        }
    }
    var details = (await client.CallAsync(new Zmk.Studio.Request
    {
        Behaviors = new Zmk.Behaviors.Request { GetBehaviorDetails = new Zmk.Behaviors.GetBehaviorDetailsRequest { BehaviorId = behavior.Id } },
    })).Behaviors.GetBehaviorDetails;
    Console.WriteLine($"{label}: customized {details.Customized}, in use {details.InUse}, slot {details.Slot}");
    Console.WriteLine(Google.Protobuf.JsonFormatter.Default.Format(await Get(false)));
    return 0;
}

// sofle combos [--set <Combo as JSON>] [--remove <slot>] [--rules <ConditionalLayer list as JSON>] [--save]
// Shows the combos and layer rules (conditional layers); changes one, saves with --save.
static async Task<int> CombosCommand(RpcClient client, string[] args)
{
    async Task<Zmk.Combos.Response> Call(Zmk.Combos.Request r) =>
        (await client.CallAsync(new Zmk.Studio.Request { Combos = r })).Combos;
    string? Arg(string name) => Array.IndexOf(args, name) is var i and >= 0 && i + 1 < args.Length ? args[i + 1] : null;
    bool Refused(Zmk.Combos.SetResult result, string what)
    {
        if (result == Zmk.Combos.SetResult.SetOk) return false;
        Console.Error.WriteLine($"{what} refused: {result}");
        return true;
    }

    if (Arg("--set") is { } json && Refused((await Call(new Zmk.Combos.Request { SetCombo = Zmk.Combos.Combo.Parser.ParseJson(json) })).SetCombo, "Combo"))
        return 1;
    if (Arg("--remove") is { } slot && Refused((await Call(new Zmk.Combos.Request { RemoveCombo = uint.Parse(slot) })).RemoveCombo, "Remove"))
        return 1;
    if (Arg("--rules") is { } rules)
    {
        var request = Zmk.Combos.SetConditionalLayersRequest.Parser.ParseJson($"{{\"conditionalLayers\": {rules}}}");
        if (Refused((await Call(new Zmk.Combos.Request { SetConditionalLayers = request })).SetConditionalLayers, "Rules")) return 1;
    }
    if (args.Contains("--save"))
    {
        var save = (await client.CallAsync(new Zmk.Studio.Request { Keymap = new Zmk.Keymap.Request { SaveChanges = true } })).Keymap.SaveChanges;
        if (save.ResultCase != Zmk.Keymap.SaveChangesResponse.ResultOneofCase.Ok)
        {
            Console.Error.WriteLine($"Save failed: {save}");
            return 1;
        }
    }

    var info = (await Call(new Zmk.Combos.Request { GetInfo = true })).GetInfo;
    Console.WriteLine($"Room for {info.MaxCombos} combos of up to {info.MaxKeysPerCombo} keys, {info.MaxConditionalLayers} layer rules.");
    foreach (var s in info.ComboSlots)
        Console.WriteLine(Google.Protobuf.JsonFormatter.Default.Format((await Call(new Zmk.Combos.Request { GetCombo = s })).GetCombo));
    foreach (var rule in info.ConditionalLayers)
        Console.WriteLine($"rule: {Google.Protobuf.JsonFormatter.Default.Format(rule)}");
    return 0;
}

// sofle settings [--set <Settings fields as JSON>] [--save]
// Shows the device settings (both halves), lighting and Bluetooth profiles; --set changes the
// given fields (the others stay), --save keeps the change.
static async Task<int> SettingsCommand(RpcClient client, string[] args)
{
    async Task<Zmk.Settings.Response> Call(Zmk.Settings.Request r) =>
        (await client.CallAsync(new Zmk.Studio.Request { Settings = r })).Settings;
    string? Arg(string name) => Array.IndexOf(args, name) is var i and >= 0 && i + 1 < args.Length ? args[i + 1] : null;
    var json = new Google.Protobuf.JsonFormatter(Google.Protobuf.JsonFormatter.Settings.Default.WithFormatDefaultValues(true));

    var current = (await Call(new Zmk.Settings.Request { GetSettings = true })).GetSettings;
    if (Arg("--set") is { } set)
    {
        // Overlay the given fields on the current values (proto3 merging would skip zeros and false).
        var merged = System.Text.Json.Nodes.JsonNode.Parse(json.Format(current.Current))!.AsObject();
        foreach (var (key, value) in System.Text.Json.Nodes.JsonNode.Parse(set)!.AsObject())
            merged[key] = value?.DeepClone();
        var result = (await Call(new Zmk.Settings.Request { SetSettings = Zmk.Settings.Settings.Parser.ParseJson(merged.ToJsonString()) })).SetSettings;
        if (result != Zmk.Settings.SetResult.SetOk)
        {
            Console.Error.WriteLine($"Settings refused: {result}");
            return 1;
        }
        await Task.Delay(300); // the right half gets it over the split link
        current = (await Call(new Zmk.Settings.Request { GetSettings = true })).GetSettings;
    }
    if (args.Contains("--save"))
    {
        var save = (await client.CallAsync(new Zmk.Studio.Request { Keymap = new Zmk.Keymap.Request { SaveChanges = true } })).Keymap.SaveChanges;
        if (save.ResultCase != Zmk.Keymap.SaveChangesResponse.ResultOneofCase.Ok)
        {
            Console.Error.WriteLine($"Save failed: {save}");
            return 1;
        }
    }

    Console.WriteLine($"Left:      {json.Format(current.Current)}");
    Console.WriteLine($"Right:     {(current.Right == null ? "(not connected or older firmware)" : current.Right.Equals(current.Current) ? "same" : json.Format(current.Right))}");
    Console.WriteLine($"Defaults:  {json.Format(current.Defaults)}");
    Console.WriteLine($"Underglow: {(current.Underglow == null ? "-" : json.Format(current.Underglow))}");
    Console.WriteLine($"Backlight: {(current.Backlight == null ? "-" : json.Format(current.Backlight))}");
    var profiles = (await Call(new Zmk.Settings.Request { GetProfiles = true })).GetProfiles;
    Console.WriteLine($"Output:    {profiles.Output}{(profiles.UsbReady ? " (USB ready)" : "")}");
    foreach (var p in profiles.Profiles)
        Console.WriteLine($"Profile {p.Index + 1}{(p.Index == profiles.Active ? "*" : " ")} {(p.Paired ? p.Address : "free")}{(p.Connected ? ", connected" : "")}{(p.Name.Length > 0 ? $", \"{p.Name}\"" : "")}");
    return 0;
}

// sofle snapshot <file>: everything Export writes, as protobuf JSON (the web app's types), for
// app/web/scripts/roundtrip.mjs: behaviors, the settings of those in use and the firmware's
// settings of the customized ones, keymap, combos and layer rules, device settings.
static async Task<int> WriteSnapshot(RpcClient client, string[] args)
{
    var file = args.Skip(1).FirstOrDefault(a => !a.StartsWith("--"));
    if (file == null)
    {
        Console.Error.WriteLine("Usage: sofle snapshot <file.json>");
        return 2;
    }
    var json = new Google.Protobuf.JsonFormatter(Google.Protobuf.JsonFormatter.Settings.Default.WithFormatDefaultValues(true));
    async Task<Zmk.Studio.RequestResponse> Call(Zmk.Studio.Request r) => await client.CallAsync(r);

    var behaviors = await ReadBehaviors(client);
    var configs = new List<string>();
    var defaults = new List<string>();
    foreach (var b in behaviors.Values.Where(b => b.Configurable))
    {
        async Task<string> Config(bool d) => json.Format((await Call(new Zmk.Studio.Request
        {
            Behaviors = new Zmk.Behaviors.Request { GetConfig = new Zmk.Behaviors.GetBehaviorConfigRequest { BehaviorId = b.Id, Defaults = d } },
        })).Behaviors.GetConfig);
        if (b.InUse) configs.Add($"{{\"id\": {b.Id}, \"config\": {await Config(false)}}}");
        if (b.Customized && !b.Slot) defaults.Add($"{{\"id\": {b.Id}, \"config\": {await Config(true)}}}");
    }
    var keymap = (await Call(new Zmk.Studio.Request { Keymap = new Zmk.Keymap.Request { GetKeymap = true } })).Keymap.GetKeymap;
    var unsaved = (await Call(new Zmk.Studio.Request { Keymap = new Zmk.Keymap.Request { CheckUnsavedChanges = true } })).Keymap.CheckUnsavedChanges;
    var combosInfo = (await Call(new Zmk.Studio.Request { Combos = new Zmk.Combos.Request { GetInfo = true } })).Combos?.GetInfo;
    var combos = new List<string>();
    foreach (var slot in combosInfo?.ComboSlots ?? [])
        combos.Add(json.Format((await Call(new Zmk.Studio.Request { Combos = new Zmk.Combos.Request { GetCombo = slot } })).Combos.GetCombo));
    var settings = (await Call(new Zmk.Studio.Request { Settings = new Zmk.Settings.Request { GetSettings = true } })).Settings?.GetSettings;
    var info = await client.GetInfoAsync();

    var text = "{\n" +
        $"\"commit\": \"{info.Left?.Commit}\",\n" +
        $"\"unsaved\": {(unsaved ? "true" : "false")},\n" +
        $"\"behaviors\": [{string.Join(",\n", behaviors.Values.Select(b => json.Format(b)))}],\n" +
        $"\"configs\": [{string.Join(",\n", configs)}],\n" +
        $"\"defaults\": [{string.Join(",\n", defaults)}],\n" +
        $"\"keymap\": {json.Format(keymap)},\n" +
        $"\"combosInfo\": {(combosInfo == null ? "null" : json.Format(combosInfo))},\n" +
        $"\"combos\": [{string.Join(",\n", combos)}],\n" +
        $"\"settings\": {(settings == null ? "null" : json.Format(settings))}\n" +
        "}\n";
    File.WriteAllText(file, text);
    Console.WriteLine($"Written: {file} ({behaviors.Count} behaviors, {keymap.Layers.Count} layers, {combos.Count} combos{(unsaved ? ", UNSAVED changes" : "")})");
    return 0;
}

// sofle test-changes: one change for each thing Export writes, then saved: a key, a layer name,
// a new layer reached by &mo, a hold-tap setting, a new macro and a new hold-tap in free slots, a
// combo, a layer rule and device settings. For scripts/test-roundtrip.ps1.
static async Task<int> TestChanges(RpcClient client)
{
    async Task<Zmk.Keymap.Response> Keymap(Zmk.Keymap.Request r) => (await client.CallAsync(new Zmk.Studio.Request { Keymap = r })).Keymap;
    async Task<Zmk.Behaviors.Response> Behaviors(Zmk.Behaviors.Request r) => (await client.CallAsync(new Zmk.Studio.Request { Behaviors = r })).Behaviors;
    async Task<Zmk.Combos.Response> Combos(Zmk.Combos.Request r) => (await client.CallAsync(new Zmk.Studio.Request { Combos = r })).Combos;
    async Task<Zmk.Settings.Response> Settings(Zmk.Settings.Request r) => (await client.CallAsync(new Zmk.Studio.Request { Settings = r })).Settings;
    void Expect(bool ok, string what)
    {
        if (!ok) throw new RpcException($"test-changes: {what} failed.");
    }

    if ((await Keymap(new Zmk.Keymap.Request { CheckUnsavedChanges = true })).CheckUnsavedChanges)
    {
        Console.Error.WriteLine("The keyboard has unsaved changes: save or discard them first.");
        return 1;
    }
    var behaviors = await ReadBehaviors(client);
    uint Id(string label) => behaviors.Values.FirstOrDefault(b => b.Label == label)?.Id ?? throw new RpcException($"No behavior &{label}.");
    uint FreeSlot(string type) => behaviors.Values.FirstOrDefault(b => b.Slot && !b.InUse && b.Type == type)?.Id ?? throw new RpcException($"No free {type} slot.");
    async Task<Zmk.Behaviors.BehaviorConfig> GetConfig(uint id) => (await Behaviors(new Zmk.Behaviors.Request
        { GetConfig = new Zmk.Behaviors.GetBehaviorConfigRequest { BehaviorId = id } })).GetConfig;
    async Task SetConfig(uint id, Zmk.Behaviors.BehaviorConfig c, string what) => Expect((await Behaviors(new Zmk.Behaviors.Request
        { SetConfig = new Zmk.Behaviors.SetBehaviorConfigRequest { BehaviorId = id, Config = c } })).SetConfig == Zmk.Behaviors.SetBehaviorConfigResult.SetBehaviorConfigOk, what);
    async Task Bind(uint layer, uint position, uint behavior, uint p1 = 0, uint p2 = 0)
    {
        var result = (await Keymap(new Zmk.Keymap.Request
        {
            SetLayerBinding = new Zmk.Keymap.SetLayerBindingRequest
                { LayerId = layer, KeyPosition = (int)position, Binding = new Zmk.Keymap.BehaviorBinding { BehaviorId = (int)behavior, Param1 = p1, Param2 = p2 } },
        })).SetLayerBinding;
        Expect(result == Zmk.Keymap.SetLayerBindingResponse.SetLayerBindingRespOk, $"binding on layer {layer} key {position} ({result})");
    }
    const uint A = 0x070004, B = 0x070005, C = 0x070006, Q = 0x070014, Esc = 0x070029, F12 = 0x070045, LShift = 0x0700E1;
    uint kp = Id("kp");

    var keymap = (await Keymap(new Zmk.Keymap.Request { GetKeymap = true })).GetKeymap;
    var last = keymap.Layers[^1];

    try
    {
    // Keymap: a key, a layer name, a new layer with a key, reached by &mo from the last layer.
    await Bind(last.Id, 2, kp, F12);
    await Keymap(new Zmk.Keymap.Request { SetLayerProps = new Zmk.Keymap.SetLayerPropsRequest { LayerId = last.Id, Name = (last.Name + " RT").Trim() } });
    var added = (await Keymap(new Zmk.Keymap.Request { AddLayer = new Zmk.Keymap.AddLayerRequest() })).AddLayer;
    Expect(added.Ok != null, $"add layer ({added.Err})");
    uint layerRt = added.Ok!.Layer.Id;
    await Keymap(new Zmk.Keymap.Request { SetLayerProps = new Zmk.Keymap.SetLayerPropsRequest { LayerId = layerRt, Name = "Roundtrip" } });
    await Bind(layerRt, 0, kp, Q);
    await Bind(last.Id, 3, Id("mo"), layerRt);

    // Behaviors: hm_l's tapping term, a new macro and a new hold-tap.
    var hm = await GetConfig(Id("hm_l"));
    hm.HoldTap.TappingTermMs += 25;
    await SetConfig(Id("hm_l"), hm, "hm_l tapping term");

    uint macro = FreeSlot("behavior-macro");
    var mc = await GetConfig(macro);
    mc.InUse = true;
    mc.Name = "RT macro";
    mc.Macro.Steps.Clear();
    mc.Macro.Steps.Add(new Zmk.Behaviors.MacroStep { Type = Zmk.Behaviors.MacroStepType.MacroStepTap });
    mc.Macro.Steps.Add(new Zmk.Behaviors.MacroStep { Type = Zmk.Behaviors.MacroStepType.MacroStepBehavior, Binding = new Zmk.Behaviors.Binding { BehaviorId = kp, Param1 = A } });
    mc.Macro.Steps.Add(new Zmk.Behaviors.MacroStep { Type = Zmk.Behaviors.MacroStepType.MacroStepBehavior, Binding = new Zmk.Behaviors.Binding { BehaviorId = kp, Param1 = B } });
    await SetConfig(macro, mc, "new macro");
    await Bind(last.Id, 4, macro);

    uint holdTap = FreeSlot("behavior-hold-tap");
    var ht = await GetConfig(holdTap);
    ht.InUse = true;
    ht.Name = "RT hold-tap";
    ht.HoldTap.TappingTermMs = 180;
    ht.HoldTap.Flavor = Zmk.Behaviors.HoldTapFlavor.Balanced;
    ht.HoldTap.HoldBehaviorId = kp;
    ht.HoldTap.TapBehaviorId = kp;
    await SetConfig(holdTap, ht, "new hold-tap");
    await Bind(last.Id, 5, holdTap, LShift, C);

    // A combo and a layer rule.
    var info = (await Combos(new Zmk.Combos.Request { GetInfo = true })).GetInfo;
    uint free = Enumerable.Range(0, (int)info.MaxCombos).Select(s => (uint)s).First(s => !info.ComboSlots.Contains(s));
    Expect((await Combos(new Zmk.Combos.Request
    {
        SetCombo = new Zmk.Combos.Combo
        {
            Slot = free, Name = "rt_combo", KeyPositions = { 1, 2 }, TimeoutMs = 40, RequirePriorIdleMs = 120,
            Layers = 1u << (int)keymap.Layers[0].Id, SlowRelease = true, Binding = new Zmk.Keymap.BehaviorBinding { BehaviorId = (int)kp, Param1 = Esc },
        },
    })).SetCombo == Zmk.Combos.SetResult.SetOk, "new combo");
    var rules = new Zmk.Combos.SetConditionalLayersRequest();
    rules.ConditionalLayers.Add(info.ConditionalLayers);
    rules.ConditionalLayers.Add(new Zmk.Combos.ConditionalLayer { IfLayers = (1u << (int)keymap.Layers[1].Id) | (1u << (int)last.Id), ThenLayer = layerRt });
    Expect((await Combos(new Zmk.Combos.Request { SetConditionalLayers = rules })).SetConditionalLayers == Zmk.Combos.SetResult.SetOk, "new layer rule");

    // Device settings.
    var s = (await Settings(new Zmk.Settings.Request { GetSettings = true })).GetSettings.Current.Clone();
    s.IdleSeconds = s.IdleSeconds == 900 ? 901u : 900u;
    s.DebouncePressMs += 1;
    s.BatteryBarMs = s.BatteryBarMs == 3000 ? 3001u : 3000u;
    s.UnderglowHueStep = s.UnderglowHueStep == 20 ? 21u : 20u;
    s.BacklightOffBattery = !s.BacklightOffBattery;
    Expect((await Settings(new Zmk.Settings.Request { SetSettings = s })).SetSettings == Zmk.Settings.SetResult.SetOk, "device settings");

    }
    catch
    {
        // Leave the keyboard as it was.
        await Keymap(new Zmk.Keymap.Request { DiscardChanges = true });
        throw;
    }

    var save = (await Keymap(new Zmk.Keymap.Request { SaveChanges = true })).SaveChanges;
    Expect(save.ResultCase == Zmk.Keymap.SaveChangesResponse.ResultOneofCase.Ok, $"save ({save})");
    Console.WriteLine("Changed and saved: a key, a layer name, a new layer with &mo, hm_l, a new macro and hold-tap, a combo, a layer rule, device settings.");
    return 0;
}

// sofle reset: deletes everything the app saved on the keyboard (keymap, behaviors, combos and
// layer rules, device settings); the keyboard then does what its firmware was built with.
static async Task<int> ResetSettings(RpcClient client)
{
    var ok = (await client.CallAsync(new Zmk.Studio.Request { Core = new Zmk.Core.Request { ResetSettings = true } })).Core.ResetSettings;
    Console.WriteLine(ok ? "Reset to the firmware's settings." : "The keyboard refused the reset.");
    return ok ? 0 : 1;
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
    // Volts, for doing the arithmetic yourself; the percentage is an estimate from a LiPo curve.
    static string Volts(uint mv) => mv == 0 ? "unknown" : (mv / 1000.0).ToString("0.00", System.Globalization.CultureInfo.InvariantCulture) + " V";
    Console.WriteLine($"Left half:   battery {Volts(status.Left?.BatteryMillivolts ?? 0)}");
    Console.WriteLine(status.Right?.Connected == true
        ? $"Right half:  connected, battery {Volts(status.Right.BatteryMillivolts)}"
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
        string Cell(Zmk.Keymap.BehaviorBinding b)
        {
            if (b.BehaviorId == 0) return "(falls through)";
            string label = behaviors.TryGetValue(b.BehaviorId, out var d) && d.Label.Length > 0 ? d.Label : $"#{b.BehaviorId}";
            string text = $"&{label}";
            if (b.Param1 != 0 || b.Param2 != 0) text += $" {b.Param1:x}";
            if (b.Param2 != 0) text += $" {b.Param2:x}";
            return text;
        }
        var cells = layer.Bindings.Select(Cell).ToList();
        for (int i = 0; i < cells.Count; i += 13)
        {
            Console.WriteLine("  " + string.Join(" | ", cells.Skip(i).Take(13)));
        }
        if (layer.SensorBindings.Count > 0)
        {
            Console.WriteLine("  encoders: " + string.Join(" | ", layer.SensorBindings.Select(Cell)));
        }
    }
    Console.WriteLine($"Free layer slots: {keymap.AvailableLayers}");
}

// { "behaviors": [GetBehaviorDetailsResponse...], "keymap": Keymap } as the app sees them
// (protobuf JSON with default values), for testing the web code against the real keyboard.
static async Task PrintKeymapJson(RpcClient client)
{
    var formatter = new Google.Protobuf.JsonFormatter(Google.Protobuf.JsonFormatter.Settings.Default.WithFormatDefaultValues(true));
    var behaviors = await ReadBehaviors(client);
    var keymap = (await client.CallAsync(new Zmk.Studio.Request { Keymap = new Zmk.Keymap.Request { GetKeymap = true } })).Keymap.GetKeymap;
    Console.WriteLine("{\"behaviors\": [" + string.Join(",", behaviors.Values.Select(b => formatter.Format(b))) + "], \"keymap\": " + formatter.Format(keymap) + "}");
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
        // A LiPo reads 3.0-4.3 V; 0 means the voltage did not come through.
        if (status.Left.BatteryMillivolts is < 3000 or > 4300) return $"left battery {status.Left.BatteryMillivolts} mV";
        if (status.Right?.Connected == true && status.Right.BatteryMillivolts is < 3000 or > 4300)
            return $"right battery {status.Right.BatteryMillivolts} mV (split voltage characteristic)";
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

    // Editing: each check changes something in RAM, then discards it. Skipped when the keyboard
    // already has unsaved changes (someone is editing: discarding would lose their work).
    async Task<Zmk.Keymap.Response> Keymap(Zmk.Keymap.Request request) =>
        (await client.CallAsync(new Zmk.Studio.Request { Keymap = request })).Keymap;
    async Task<Zmk.Keymap.Keymap> ReadKeymap() => (await Keymap(new Zmk.Keymap.Request { GetKeymap = true })).GetKeymap;
    async Task<bool> Unsaved() => (await Keymap(new Zmk.Keymap.Request { CheckUnsavedChanges = true })).CheckUnsavedChanges;
    async Task Discard() => await Keymap(new Zmk.Keymap.Request { DiscardChanges = true });

    if (await Unsaved())
    {
        Console.WriteLine("skip  editing checks: the keyboard has unsaved changes");
    }
    else
    {
        var before = await ReadKeymap();
        var behaviors = await ReadBehaviors(client);
        uint none = behaviors.Values.First(b => b.Type == "behavior-none").Id;
        var last = before.Layers[^1];

        await Check("keymap.set_layer_binding + discard", async () =>
        {
            var set = (await Keymap(new Zmk.Keymap.Request
            {
                SetLayerBinding = new Zmk.Keymap.SetLayerBindingRequest
                    { LayerId = last.Id, KeyPosition = 2, Binding = new Zmk.Keymap.BehaviorBinding { BehaviorId = (int)none } },
            })).SetLayerBinding;
            if (set != Zmk.Keymap.SetLayerBindingResponse.SetLayerBindingRespOk) return $"set: {set}";
            if (!await Unsaved()) return "no unsaved changes after a set";
            await Discard();
            var after = (await ReadKeymap()).Layers[^1].Bindings[2];
            return after.Equals(last.Bindings[2]) ? null : $"after discard: {after}";
        });

        await Check("keymap.set_sensor_binding + discard (encoder bindings)", async () =>
        {
            var layer0 = before.Layers[0];
            if (layer0.SensorBindings.Count == 0) return "no encoder bindings reported";
            var set = (await Keymap(new Zmk.Keymap.Request
            {
                SetSensorBinding = new Zmk.Keymap.SetSensorBindingRequest
                    { LayerId = layer0.Id, SensorIndex = 0, Binding = new Zmk.Keymap.BehaviorBinding() },
            })).SetSensorBinding;
            if (set != Zmk.Keymap.SetLayerBindingResponse.SetLayerBindingRespOk) return $"set: {set}";
            var cleared = (await ReadKeymap()).Layers[0].SensorBindings[0];
            if (cleared.BehaviorId != 0) return $"not cleared: {cleared}";
            if (!await Unsaved()) return "no unsaved changes after a set";
            await Discard();
            var after = (await ReadKeymap()).Layers[0].SensorBindings[0];
            return after.Equals(layer0.SensorBindings[0]) ? null : $"after discard: {after}";
        });

        await Check("keymap.set_layer_props + discard (name comes back)", async () =>
        {
            await Keymap(new Zmk.Keymap.Request { SetLayerProps = new Zmk.Keymap.SetLayerPropsRequest { LayerId = last.Id, Name = "Selftest" } });
            if ((await ReadKeymap()).Layers[^1].Name != "Selftest") return "name not set";
            if (!await Unsaved()) return "a rename alone is no unsaved change";
            await Discard();
            var name = (await ReadKeymap()).Layers[^1].Name;
            return name == last.Name ? null : $"after discard: \"{name}\"";
        });

        await Check("keymap.add_layer / remove_layer + discard", async () =>
        {
            if (before.AvailableLayers == 0) return "no free layer slots";
            var added = (await Keymap(new Zmk.Keymap.Request { AddLayer = new Zmk.Keymap.AddLayerRequest() })).AddLayer;
            if (added.Ok == null) return $"add: {added.Err}";
            var keymap = await ReadKeymap();
            if (keymap.Layers.Count != before.Layers.Count + 1) return $"{keymap.Layers.Count} layers after add";
            var removed = (await Keymap(new Zmk.Keymap.Request
                { RemoveLayer = new Zmk.Keymap.RemoveLayerRequest { LayerIndex = added.Ok.Index } })).RemoveLayer;
            if (removed.Ok == null) return $"remove: {removed.Err}";
            await Discard();
            keymap = await ReadKeymap();
            return keymap.Layers.Count == before.Layers.Count && keymap.AvailableLayers == before.AvailableLayers
                ? null : $"after discard: {keymap.Layers.Count} layers, {keymap.AvailableLayers} free";
        });

        // Behavior settings (phase 3).
        async Task<Zmk.Behaviors.Response> Behaviors(Zmk.Behaviors.Request request) =>
            (await client.CallAsync(new Zmk.Studio.Request { Behaviors = request })).Behaviors;
        async Task<Zmk.Behaviors.BehaviorConfig> GetConfig(uint id, bool defaults = false) =>
            (await Behaviors(new Zmk.Behaviors.Request
                { GetConfig = new Zmk.Behaviors.GetBehaviorConfigRequest { BehaviorId = id, Defaults = defaults } })).GetConfig;
        async Task<Zmk.Behaviors.SetBehaviorConfigResult> SetConfig(uint id, Zmk.Behaviors.BehaviorConfig config) =>
            (await Behaviors(new Zmk.Behaviors.Request
                { SetConfig = new Zmk.Behaviors.SetBehaviorConfigRequest { BehaviorId = id, Config = config } })).SetConfig;
        const Zmk.Behaviors.SetBehaviorConfigResult ConfigOk = Zmk.Behaviors.SetBehaviorConfigResult.SetBehaviorConfigOk;

        var hm = behaviors.Values.FirstOrDefault(b => b.Label == "hm_l");
        await Check("behaviors.get_config: hm_l is a configurable hold-tap", async () =>
        {
            if (hm == null) return "no hm_l";
            if (!hm.Configurable) return "hm_l is not configurable (firmware older than phase 3?)";
            var c = await GetConfig(hm.Id);
            return c.HoldTap == null ? $"config is {c.ConfigCase}" : c.HoldTap.TappingTermMs > 0 ? null : "tapping term 0";
        });

        await Check("behaviors.set_config + discard (hm_l tapping term)", async () =>
        {
            if (hm == null || !hm.Configurable) return "hm_l not configurable";
            var step = "get";
            try
            {
                var original = await GetConfig(hm.Id);
                var changed = original.Clone();
                changed.HoldTap.TappingTermMs += 50;
                step = "set";
                var set = await SetConfig(hm.Id, changed);
                if (set != ConfigOk) return $"set: {set}";
                step = "get after set";
                if ((await GetConfig(hm.Id)).HoldTap.TappingTermMs != changed.HoldTap.TappingTermMs) return "not applied";
                step = "unsaved";
                if (!await Unsaved()) return "no unsaved changes after a set";
                step = "discard";
                await Discard();
                step = "get after discard";
                var after = await GetConfig(hm.Id);
                return after.Equals(original) ? null : $"after discard: {after}";
            }
            catch (Exception e) { return $"{step}: {e.Message}"; }
        });

        var slot = behaviors.Values.FirstOrDefault(b => b.Slot && !b.InUse && b.Type == "behavior-hold-tap");
        await Check("free slot: take, refused to free while bound, discard", async () =>
        {
            if (slot == null) return "no free hold-tap slot";
            var config = await GetConfig(slot.Id);
            config.InUse = true;
            config.Name = "Selftest";
            var set = await SetConfig(slot.Id, config);
            if (set != ConfigOk) return $"take: {set}";
            var details = (await Behaviors(new Zmk.Behaviors.Request
                { GetBehaviorDetails = new Zmk.Behaviors.GetBehaviorDetailsRequest { BehaviorId = slot.Id } })).GetBehaviorDetails;
            if (!details.InUse || details.Name != "Selftest") return $"details: in use {details.InUse}, name \"{details.Name}\"";
            var bound = (await Keymap(new Zmk.Keymap.Request
            {
                SetLayerBinding = new Zmk.Keymap.SetLayerBindingRequest
                {
                    LayerId = last.Id, KeyPosition = 2,
                    Binding = new Zmk.Keymap.BehaviorBinding { BehaviorId = (int)slot.Id, Param1 = 0x070004, Param2 = 0x070005 },
                },
            })).SetLayerBinding;
            if (bound != Zmk.Keymap.SetLayerBindingResponse.SetLayerBindingRespOk) return $"bind: {bound}";
            config.InUse = false;
            var free = await SetConfig(slot.Id, config);
            if (free != Zmk.Behaviors.SetBehaviorConfigResult.SetBehaviorConfigErrInUse) return $"freeing a bound slot: {free}";
            await Discard();
            var after = await GetConfig(slot.Id);
            return !after.InUse && after.Name == "" ? null : $"after discard: in use {after.InUse}, name \"{after.Name}\"";
        });

        var macroSlot = behaviors.Values.FirstOrDefault(b => b.Slot && !b.InUse && b.Type == "behavior-macro");
        await Check("macro running itself is refused (loop)", async () =>
        {
            if (macroSlot == null) return "no free macro slot";
            var config = await GetConfig(macroSlot.Id);
            config.InUse = true;
            config.Macro.Steps.Clear();
            config.Macro.Steps.Add(new Zmk.Behaviors.MacroStep
                { Type = Zmk.Behaviors.MacroStepType.MacroStepBehavior, Binding = new Zmk.Behaviors.Binding { BehaviorId = macroSlot.Id } });
            var set = await SetConfig(macroSlot.Id, config);
            if (await Unsaved()) await Discard();
            return set == Zmk.Behaviors.SetBehaviorConfigResult.SetBehaviorConfigErrLoop ? null : $"set: {set}";
        });

        // Combos and conditional layers (phase 4).
        async Task<Zmk.Combos.Response> Combos(Zmk.Combos.Request request) =>
            (await client.CallAsync(new Zmk.Studio.Request { Combos = request })).Combos;
        async Task<Zmk.Combos.InfoResponse> Info() => (await Combos(new Zmk.Combos.Request { GetInfo = true })).GetInfo;
        async Task<Zmk.Combos.Combo> GetCombo(uint slot) => (await Combos(new Zmk.Combos.Request { GetCombo = slot })).GetCombo;
        async Task<Zmk.Combos.SetResult> SetCombo(Zmk.Combos.Combo combo) => (await Combos(new Zmk.Combos.Request { SetCombo = combo })).SetCombo;
        const Zmk.Combos.SetResult ComboOk = Zmk.Combos.SetResult.SetOk;

        Zmk.Combos.InfoResponse? info = null;
        await Check("combos.get_info: the keymap's combo and layer rule", async () =>
        {
            info = await Info();
            if (info.MaxCombos == 0) return "no room for combos (firmware older than phase 4?)";
            if (info.ComboSlots.Count == 0) return "no combos";
            var first = await GetCombo(info.ComboSlots[0]);
            if (first.KeyPositions.Count < 2 || first.Name == "") return $"combo {info.ComboSlots[0]}: {first}";
            return info.ConditionalLayers.Count > 0 ? null : "no conditional layers";
        });

        await Check("combos: add, change, remove + discard", async () =>
        {
            if (info == null || info.MaxCombos == 0) return "no combos";
            var free = Enumerable.Range(0, (int)info.MaxCombos).Select(s => (uint)s).FirstOrDefault(s => !info.ComboSlots.Contains(s), uint.MaxValue);
            if (free == uint.MaxValue) return "no free combo slot";
            var original = await GetCombo(info.ComboSlots[0]);
            var added = new Zmk.Combos.Combo
            {
                Slot = free, Name = "selftest", KeyPositions = { 1, 2, 3 }, TimeoutMs = 40, RequirePriorIdleMs = -1, Layers = 1,
                Binding = new Zmk.Keymap.BehaviorBinding { BehaviorId = (int)none },
            };
            var set = await SetCombo(added);
            if (set != ComboOk) return $"add: {set}";
            var back = await GetCombo(free);
            if (!back.Equals(added)) return $"read back: {back}";
            var changed = original.Clone();
            changed.TimeoutMs += 20;
            set = await SetCombo(changed);
            if (set != ComboOk) return $"change: {set}";
            var removed = (await Combos(new Zmk.Combos.Request { RemoveCombo = original.Slot })).RemoveCombo;
            if (removed != ComboOk) return $"remove: {removed}";
            if ((await GetCombo(original.Slot)).KeyPositions.Count != 0) return "still there after remove";
            if (!await Unsaved()) return "no unsaved changes";
            await Discard();
            var after = await Info();
            if (!after.Equals(info)) return $"after discard: {after}";
            var restored = await GetCombo(original.Slot);
            return restored.Equals(original) ? null : $"after discard: {restored}";
        });

        await Check("combos: one key, a key that does not exist, an unknown behavior are refused", async () =>
        {
            if (info == null || info.MaxCombos == 0) return "no combos";
            var free = Enumerable.Range(0, (int)info.MaxCombos).Select(s => (uint)s).First(s => !info.ComboSlots.Contains(s));
            Zmk.Combos.Combo Make(params uint[] keys) => new()
                { Slot = free, KeyPositions = { keys }, TimeoutMs = 50, RequirePriorIdleMs = -1, Binding = new Zmk.Keymap.BehaviorBinding { BehaviorId = (int)none } };
            var one = await SetCombo(Make(5));
            var beyond = await SetCombo(Make(5, 200));
            var unknown = Make(5, 6);
            unknown.Binding.BehaviorId = 0x7ff0;
            var unknownResult = await SetCombo(unknown);
            var noSlot = Make(5, 6);
            noSlot.Slot = info.MaxCombos;
            var noSlotResult = await SetCombo(noSlot);
            if (await Unsaved()) await Discard();
            return one == Zmk.Combos.SetResult.SetErrInvalid && beyond == Zmk.Combos.SetResult.SetErrInvalid &&
                   unknownResult == Zmk.Combos.SetResult.SetErrUnknownBehavior && noSlotResult == Zmk.Combos.SetResult.SetErrNoSlot
                ? null : $"one key {one}, key 200 {beyond}, unknown behavior {unknownResult}, slot {info.MaxCombos} {noSlotResult}";
        });

        await Check("combos: a behavior slot a combo binds cannot be freed", async () =>
        {
            if (info == null || info.MaxCombos == 0 || macroSlot == null) return "no combos or no free macro slot";
            var config = await GetConfig(macroSlot.Id);
            config.InUse = true;
            if (await SetConfig(macroSlot.Id, config) != ConfigOk) return "take the macro slot";
            var free = Enumerable.Range(0, (int)info.MaxCombos).Select(s => (uint)s).First(s => !info.ComboSlots.Contains(s));
            var set = await SetCombo(new Zmk.Combos.Combo
            {
                Slot = free, KeyPositions = { 7, 8 }, TimeoutMs = 50, RequirePriorIdleMs = -1,
                Binding = new Zmk.Keymap.BehaviorBinding { BehaviorId = (int)macroSlot.Id },
            });
            config.InUse = false;
            var freed = await SetConfig(macroSlot.Id, config);
            await Discard();
            return set == ComboOk && freed == Zmk.Behaviors.SetBehaviorConfigResult.SetBehaviorConfigErrInUse
                ? null : $"combo {set}, freeing {freed}";
        });

        await Check("conditional layers: set + discard, a rule turning on its own layer is refused", async () =>
        {
            if (info == null || info.MaxConditionalLayers == 0) return "no conditional layers";
            var request = new Zmk.Combos.SetConditionalLayersRequest();
            request.ConditionalLayers.Add(info.ConditionalLayers);
            request.ConditionalLayers.Add(new Zmk.Combos.ConditionalLayer { IfLayers = 0b11, ThenLayer = last.Id });
            var set = (await Combos(new Zmk.Combos.Request { SetConditionalLayers = request })).SetConditionalLayers;
            if (set != ComboOk) return $"set: {set}";
            if ((await Info()).ConditionalLayers.Count != info.ConditionalLayers.Count + 1) return "not applied";
            var self = new Zmk.Combos.SetConditionalLayersRequest
                { ConditionalLayers = { new Zmk.Combos.ConditionalLayer { IfLayers = 0b110, ThenLayer = 2 } } };
            var selfResult = (await Combos(new Zmk.Combos.Request { SetConditionalLayers = self })).SetConditionalLayers;
            await Discard();
            var after = await Info();
            if (!after.ConditionalLayers.Equals(info.ConditionalLayers)) return $"after discard: {after}";
            return selfResult == Zmk.Combos.SetResult.SetErrInvalid ? null : $"own layer: {selfResult}";
        });

        // Device settings (phase 5).
        async Task<Zmk.Settings.Response> SettingsCall(Zmk.Settings.Request request) =>
            (await client.CallAsync(new Zmk.Studio.Request { Settings = request })).Settings;
        async Task<Zmk.Settings.GetSettingsResponse> GetSettings() =>
            (await SettingsCall(new Zmk.Settings.Request { GetSettings = true })).GetSettings;
        async Task<Zmk.Settings.SetResult> SetSettings(Zmk.Settings.Settings s) =>
            (await SettingsCall(new Zmk.Settings.Request { SetSettings = s })).SetSettings;
        // The right half gets changes over the split link: wait until it reports `expected`.
        async Task<bool> RightFollows(Zmk.Settings.Settings expected)
        {
            for (int i = 0; i < 20; i++)
            {
                if ((await GetSettings()).Right?.Equals(expected) == true) return true;
                await Task.Delay(100);
            }
            return false;
        }

        Zmk.Settings.GetSettingsResponse? settings = null;
        await Check("settings.get_settings: values, firmware defaults, right half in sync", async () =>
        {
            settings = await GetSettings();
            if (settings.Current == null || settings.Defaults == null || settings.Features == null)
                return "no settings (firmware older than phase 5?)";
            if (settings.Defaults.IdleSeconds == 0 || settings.Defaults.BatteryIntervalSeconds == 0)
                return $"odd defaults: {settings.Defaults}";
            var status = (await client.CallAsync(new Zmk.Studio.Request { Device = new Zmk.Device.Request { GetStatus = true } })).Device.GetStatus;
            if (status.Right?.Connected != true) return null;
            if (settings.Right == null) return "right half connected but reports no settings (older firmware there?)";
            return settings.Right.Equals(settings.Current) ? null : $"right half differs: {settings.Right}";
        });

        await Check("settings: change + discard, the right half follows both", async () =>
        {
            if (settings?.Current == null) return "no settings";
            var changed = settings.Current.Clone();
            changed.IdleSeconds = settings.Current.IdleSeconds == 600 ? 601u : 600u;
            changed.DebouncePressMs = settings.Current.DebouncePressMs + 1;
            var set = await SetSettings(changed);
            if (set != Zmk.Settings.SetResult.SetOk) return $"set: {set}";
            var now = await GetSettings();
            if (!now.Current.Equals(changed)) return $"not applied: {now.Current}";
            if (!await Unsaved()) return "not reported as unsaved";
            bool right = settings.Right == null || await RightFollows(changed);
            // Two changes back to back (the second while the first may still be on its way).
            var first = changed.Clone();
            first.DebounceReleaseMs = changed.DebounceReleaseMs + 1;
            var second = first.Clone();
            second.DebounceReleaseMs = changed.DebounceReleaseMs + 2;
            var quick = new[] { await SetSettings(first), await SetSettings(second) };
            if (quick.Any(r => r != Zmk.Settings.SetResult.SetOk)) return $"quick sets: {string.Join(", ", quick)}";
            bool rightQuick = settings.Right == null || await RightFollows(second);
            await Discard();
            var after = await GetSettings();
            if (!after.Current.Equals(settings.Current)) return $"after discard: {after.Current}";
            if (!right) return "the right half did not get the change";
            if (!rightQuick) return "the right half missed the second of two quick changes";
            return settings.Right == null || await RightFollows(settings.Current) ? null : "the right half did not get the discard";
        });

        await Check("settings: out-of-range values are refused", async () =>
        {
            if (settings?.Current == null) return "no settings";
            var idle = settings.Current.Clone();
            idle.IdleSeconds = 3;
            var range = settings.Current.Clone();
            range.UnderglowBrightnessMin = 80;
            range.UnderglowBrightnessMax = 50;
            var step = settings.Current.Clone();
            step.UnderglowHueStep = 0;
            var results = new[] { await SetSettings(idle), await SetSettings(range), await SetSettings(step) };
            if (!(await GetSettings()).Current.Equals(settings.Current)) return "a refused value was applied";
            return results.All(r => r == Zmk.Settings.SetResult.SetErrInvalid) ? null : $"results: {string.Join(", ", results)}";
        });

        await Check("settings: lighting accepts its current state, refuses a bad effect", async () =>
        {
            if (settings?.Underglow == null) return settings?.Features?.Underglow == true ? "no underglow state" : null;
            var same = await SettingsCall(new Zmk.Settings.Request { SetUnderglow = settings.Underglow });
            var bad = settings.Underglow.Clone();
            bad.Effect = 99;
            var badResult = await SettingsCall(new Zmk.Settings.Request { SetUnderglow = bad });
            return same.SetUnderglow == Zmk.Settings.SetResult.SetOk && badResult.SetUnderglow == Zmk.Settings.SetResult.SetErrInvalid
                ? null : $"same {same.SetUnderglow}, bad effect {badResult.SetUnderglow}";
        });

        await Check("settings.get_profiles: Bluetooth profiles and output", async () =>
        {
            var p = (await SettingsCall(new Zmk.Settings.Request { GetProfiles = true })).GetProfiles;
            if (p.Profiles.Count == 0) return "no profiles";
            return p.Active < p.Profiles.Count ? null : $"active {p.Active} of {p.Profiles.Count}";
        });

        if (await Unsaved())
        {
            Console.WriteLine("FAIL  unsaved changes left after the editing checks");
            failures++;
        }
    }

    Console.WriteLine(failures == 0 ? "All checks passed." : $"{failures} check(s) failed.");
    return failures == 0 ? 0 : 1;
}

using SofleManager.Core;

// sofle [info|status|selftest] [--usb|--ble]
var command = args.FirstOrDefault(a => !a.StartsWith("--")) ?? "info";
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
            PrintInfo(await client.GetInfoAsync());
            break;
        case "status":
            PrintStatus(await client.GetStatusAsync());
            break;
        case "selftest":
            return await SelfTest(client);
        default:
            Console.Error.WriteLine($"Unknown command '{command}'. Use info, status or selftest.");
            return 2;
    }
    return 0;
}
catch (RpcException e)
{
    Console.Error.WriteLine(e.Message);
    return 1;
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

    Console.WriteLine(failures == 0 ? "All checks passed." : $"{failures} check(s) failed.");
    return failures == 0 ? 0 : 1;
}

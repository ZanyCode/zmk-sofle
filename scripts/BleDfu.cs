// Uploads firmware to a keyboard half whose Adafruit nRF52 bootloader is in Bluetooth DFU mode,
// using Windows' own Bluetooth stack (legacy Nordic DFU, SDK 11 protocol).
//
// Compiled by scripts/flash-ble.ps1 with the .NET Framework compiler that ships with Windows,
// so it is C# 5: no string interpolation, no "?.", no "out var". Only the per-area .winmd
// files in System32 are referenced (no Windows SDK), so the AsTask/AsBuffer helpers of
// System.Runtime.WindowsRuntime are not available: see Await and ToBuffer.
//
// Usage: BleDfu.exe <package.zip> [scan seconds] [half halves-file [packets per receipt [packet size]]]
// (0 for packets per receipt or packet size: automatic, see ImagePacketSize)
// (pass "-" as the half to skip the half check)
// The .zip is the package scripts/build.sh writes next to each .uf2. With a half ("left" or
// "right") and a halves file, the upload only goes ahead if the half found is that half: both
// halves advertise the same name in update mode, so the halves file remembers each one's
// Bluetooth address (one "ADDRESS=half" line each), confirmed by the user the first time.
//
// Every run writes a log to %LOCALAPPDATA%\zmk-sofle\logs\ble-<time>-<half>.log (the last
// line of the output names it; the newest 50 are kept): the adapter, advertisements, link
// parameters and their changes, every control write and notification with timestamps, and per
// batch of image packets how long the writes and the receipt took. When the upload fails it adds
// a post-mortem: link state, answers arriving late, whether the bootloader still answers a
// plain GATT read, and whether it advertises again after the disconnect. See "Diagnosing a
// stalled upload" in docs/management-app-plan.md.
//
// A failed upload is retried from scratch (MaxAttempts) where the bootloader allows it: the
// zmk-sofle bootloader restarts in Bluetooth update mode when the link drops. Environment
// switches for tests: ZMK_SOFLE_DFU_DROP_TEST, ZMK_SOFLE_DFU_PROBE, ZMK_SOFLE_DFU_NO_REANCHOR
// (see DropTest, ProbeTarget, SlowLink, and bootloader/README.md).

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.Advertisement;
using Windows.Devices.Bluetooth.GenericAttributeProfile;
using Windows.Foundation;
using Windows.Storage.Streams;

public static class BleDfu {
    static readonly Guid DfuService = new Guid("00001530-1212-efde-1523-785feabcd123");
    static readonly Guid ControlPointUuid = new Guid("00001531-1212-efde-1523-785feabcd123");
    static readonly Guid PacketUuid = new Guid("00001532-1212-efde-1523-785feabcd123");

    // Control point op codes and responses.
    const byte OpStartDfu = 0x01, OpInitParams = 0x02, OpReceiveImage = 0x03, OpValidate = 0x04,
               OpActivateAndReset = 0x05, OpPacketReceiptRequest = 0x08;
    const byte OpResponse = 0x10, OpPacketReceipt = 0x11;
    const byte ImageTypeApplication = 0x04;

    const int PacketSize = 20;         // ATT MTU 23, which every DFU bootloader accepts

    // Image packet size and flow control, from the Adafruit nRF52 bootloader source:
    // - Up to 0.9.x the DFU packet characteristic is at most 20 bytes long (MAX_DFU_PKT_LEN).
    //   Longer write commands are dropped by the SoftDevice without any error, so the upload
    //   stalls waiting for the first receipt. From 0.10.0 it takes up to 244 bytes (MTU 247).
    // - Each packet waits in one of HCI_RX_BUF_QUEUE_SIZE buffers (8 up to 0.9.x, 16 from
    //   0.10.0) until it is in flash. Upstream confirms a batch once it has *received* it, so on
    //   a link faster than the flash the buffers overflow ("operation failed"); the zmk-sofle
    //   bootloader (bootloader/README.md) confirms once the batch is written, and then at most
    //   half the buffers per batch can never overflow them.
    // 0 = automatic from the bootloader version (Device Information, firmware revision):
    // 0.10.0+: the largest packet the link allows, 8 per receipt; older: 20 bytes, 40 per
    // receipt (20-byte writes are quick enough that this never overflowed in practice).
    static int ImagePacketSize = 0;
    static int PacketsPerReceipt = 0;
    static readonly Guid DeviceInformationService = new Guid("0000180a-0000-1000-8000-00805f9b34fb");
    static readonly Guid FirmwareRevisionUuid = new Guid("00002a26-0000-1000-8000-00805f9b34fb");

    static GattCharacteristic controlPoint;
    static GattCharacteristic packet;
    static readonly BlockingCollection<byte[]> notifications = new BlockingCollection<byte[]>();

    // Diagnostics (see the header): the log, and where the upload was when it stopped.
    static readonly System.Diagnostics.Stopwatch clock = System.Diagnostics.Stopwatch.StartNew();
    static readonly object logGate = new object();
    static StreamWriter log;
    static string logPath = "";
    static string phase = "starting";
    static int sentBytes, confirmedBytes, notificationCount;
    static double lastNotificationAt = -1;
    static double phaseStartedAt, linkLostAt = -1;

    // Put into the notification queue when the link drops: the bootloader's update session is
    // gone then (Windows reconnects by itself, but to a bootloader that no longer expects us),
    // so waiting for an answer is pointless.
    static readonly byte[] LinkLost = new byte[0];

    // Retries after a failed upload (lost link, stall, rejected step): the half is looked for
    // again by its address and the update starts over. Safe only where the bootloader comes back
    // in a clean state: always before the START command (nothing erased yet), and after it only
    // with the zmk-sofle bootloader (bootloader/README.md), which restarts in Bluetooth update
    // mode when the link drops. The stock bootloader cannot recover then: after the erase it
    // resets into USB-only update mode.
    const int MaxAttempts = 3;
    const int RetryScanSeconds = 30;
    const string RecoveringBootloaderMarker = "sofle";
    static string bootloaderVersion = "";
    static bool startSent;
    // Bumped per attempt; Bluetooth event handlers of an earlier attempt ignore themselves.
    static int attemptNumber;

    class RetryUpload : Exception {
        public RetryUpload(string message) : base(message) { }
    }

    static void SetPhase(string name) {
        phase = name;
        phaseStartedAt = clock.Elapsed.TotalSeconds;
    }

    public static int Main(string[] args) {
        if (args.Length < 1) {
            Console.Error.WriteLine("Usage: BleDfu.exe <package.zip> [scan seconds]");
            return 2;
        }
        // Logs and messages with "1.5", not the user's "1,5" (also on the threads that run the
        // Bluetooth event handlers).
        System.Globalization.CultureInfo.DefaultThreadCurrentCulture = System.Globalization.CultureInfo.InvariantCulture;
        Thread.CurrentThread.CurrentCulture = System.Globalization.CultureInfo.InvariantCulture;
        OpenLog(args.Length > 3 && args[2] != "-" ? args[2] : "half");
        Trace("args: " + string.Join(" ", args));
        // Environment.OSVersion reports 6.2 to programs without a manifest.
        Trace("windows build " + Microsoft.Win32.Registry.GetValue(@"HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows NT\CurrentVersion", "CurrentBuild", "?") +
              "." + Microsoft.Win32.Registry.GetValue(@"HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows NT\CurrentVersion", "UBR", "?"));
        try {
            return Run(args);
        } finally {
            Trace("exit, phase " + phase);
            if (log != null) {
                log.Dispose();
                Console.WriteLine("Log: " + logPath);
            }
        }
    }

    static int Run(string[] args) {
        int scanSeconds = args.Length > 1 ? int.Parse(args[1]) : 60;
        // half and halves file come as a pair; "-" as the half skips the check.
        string half = args.Length > 3 && args[2] != "-" ? args[2] : "";
        string halvesFile = args.Length > 3 ? args[3] : "";
        if (args.Length > 4) {
            PacketsPerReceipt = Math.Max(0, Math.Min(250, int.Parse(args[4])));
        }
        if (args.Length > 5) {
            ImagePacketSize = Math.Max(0, Math.Min(244, int.Parse(args[5]))) / 4 * 4;
        }
        try {
            byte[] image, init;
            ReadPackage(args[0], out image, out init);
            Say("Firmware: " + image.Length / 1024 + " KB");
            Trace("image " + image.Length + " bytes, init packet " + init.Length + " bytes");
            LogAdapter();

            ulong address = 0;
            BluetoothAddressType addressType;
            for (int attempt = 1; ; attempt++) {
                SetPhase("scanning");
                if (attempt == 1) {
                    if (!Scan(scanSeconds, 0, out address, out addressType)) {
                        SayError("No keyboard half in Bluetooth update mode found within " + scanSeconds + " s.");
                        return 1;
                    }
                    if (half.Length > 0 && !IsExpectedHalf(address, half, halvesFile)) {
                        return 3;
                    }
                } else if (!Scan(RetryScanSeconds, address, out address, out addressType)) {
                    SayError("The half did not come back in Bluetooth update mode within " + RetryScanSeconds + " s.");
                    return 1;
                }
                try {
                    Upload(address, addressType, image, init, attempt < MaxAttempts);
                    SetPhase("done");
                    return 0;
                } catch (RetryUpload e) {
                    Say("Attempt " + attempt + " failed (" + e.Message + "), starting over (" + (attempt + 1) + " of " + MaxAttempts + ") ...");
                }
            }
        } catch (Exception e) {
            Exception inner = e is AggregateException ? e.InnerException : e;
            SayError("Failed: " + inner.Message);
            Trace("exception: " + inner);
            return 1;
        }
    }

    static bool IsExpectedHalf(ulong address, string half, string halvesFile) {
        string key = address.ToString("X12");
        Dictionary<string, string> known = new Dictionary<string, string>();
        if (File.Exists(halvesFile)) {
            foreach (string line in File.ReadAllLines(halvesFile)) {
                string[] parts = line.Split('=');
                if (parts.Length == 2) {
                    known[parts[0].Trim()] = parts[1].Trim();
                }
            }
        }

        string knownHalf;
        if (known.TryGetValue(key, out knownHalf)) {
            if (!string.Equals(knownHalf, half, StringComparison.OrdinalIgnoreCase)) {
                Console.Error.WriteLine("This is the " + knownHalf + " half, but the firmware is for the " + half +
                                        " half. Nothing was uploaded.");
                Console.Error.WriteLine("(Wrongly remembered? Edit " + halvesFile + ".)");
                return false;
            }
            Say("Recognised as the " + half + " half.");
            return true;
        }

        Console.Write("First Bluetooth update of this half. Is it the " + half + " half? [y/N] ");
        string answer = Console.ReadLine();
        if (answer == null || !answer.Trim().StartsWith("y", StringComparison.OrdinalIgnoreCase)) {
            Console.Error.WriteLine("Nothing was uploaded.");
            return false;
        }
        Directory.CreateDirectory(Path.GetDirectoryName(halvesFile));
        File.AppendAllText(halvesFile, key + "=" + half.ToLowerInvariant() + Environment.NewLine);
        return true;
    }

    static void ReadPackage(string path, out byte[] image, out byte[] init) {
        using (ZipArchive zip = ZipFile.OpenRead(path)) {
            string manifest = ReadText(zip, "manifest.json");
            image = ReadEntry(zip, Regex.Match(manifest, "\"bin_file\"\\s*:\\s*\"([^\"]+)\"").Groups[1].Value);
            init = ReadEntry(zip, Regex.Match(manifest, "\"dat_file\"\\s*:\\s*\"([^\"]+)\"").Groups[1].Value);
        }
    }

    static string ReadText(ZipArchive zip, string name) {
        return System.Text.Encoding.UTF8.GetString(ReadEntry(zip, name));
    }

    static byte[] ReadEntry(ZipArchive zip, string name) {
        ZipArchiveEntry entry = zip.GetEntry(name);
        if (entry == null) {
            throw new InvalidDataException("The package has no " + name + ".");
        }
        using (Stream s = entry.Open())
        using (MemoryStream m = new MemoryStream()) {
            s.CopyTo(m);
            return m.ToArray();
        }
    }

    // Finds the strongest device advertising the DFU service (the bootloader calls itself "AdaDFU");
    // with only != 0 just that address (a retry: the same half again).
    static bool Scan(int seconds, ulong only, out ulong address, out BluetoothAddressType addressType) {
        Say(only == 0 ? "Looking for a half in Bluetooth update mode ..." : "Waiting for " + FormatAddress(only) + " to advertise again ...");
        object gate = new object();
        bool found = false;
        ulong bestAddress = 0;
        BluetoothAddressType bestType = BluetoothAddressType.Random;
        short bestRssi = short.MinValue;
        string bestName = "";
        DateTime firstSeen = DateTime.MaxValue;
        HashSet<ulong> seen = new HashSet<ulong>();

        BluetoothLEAdvertisementWatcher watcher = new BluetoothLEAdvertisementWatcher();
        watcher.ScanningMode = BluetoothLEScanningMode.Active;
        watcher.Received += (s, e) => {
            string name = e.Advertisement.LocalName ?? "";
            bool isDfu = e.Advertisement.ServiceUuids.Contains(DfuService) || name.IndexOf("DFU", StringComparison.OrdinalIgnoreCase) >= 0;
            if (!isDfu || (only != 0 && e.BluetoothAddress != only)) {
                return;
            }
            lock (gate) {
                if (seen.Add(e.BluetoothAddress)) {
                    Trace("advertising: " + FormatAddress(e.BluetoothAddress) + " " + e.BluetoothAddressType + " \"" + name +
                          "\" " + e.RawSignalStrengthInDBm + " dBm, " + e.AdvertisementType);
                }
                if (!found || e.RawSignalStrengthInDBm > bestRssi) {
                    if (!found) {
                        firstSeen = DateTime.Now;
                    }
                    found = true;
                    bestAddress = e.BluetoothAddress;
                    bestType = e.BluetoothAddressType;
                    bestRssi = e.RawSignalStrengthInDBm;
                    if (name.Length > 0) {
                        bestName = name;
                    }
                }
            }
        };
        watcher.Start();
        DateTime deadline = DateTime.Now.AddSeconds(seconds);
        while (DateTime.Now < deadline) {
            lock (gate) {
                // Listen a little longer once something shows up, in case there are two.
                if (found && DateTime.Now > firstSeen.AddSeconds(2)) {
                    break;
                }
            }
            Thread.Sleep(100);
        }
        watcher.Stop();

        address = bestAddress;
        addressType = bestType;
        if (found) {
            Say("Found " + (bestName.Length > 0 ? bestName : "DFU device") + " (" + FormatAddress(bestAddress) + ", " + bestRssi + " dBm)");
        }
        return found;
    }

    static string FormatAddress(ulong a) {
        string hex = a.ToString("X12");
        return string.Join(":", Enumerable.Range(0, 6).Select(i => hex.Substring(i * 2, 2)));
    }

    static void Upload(ulong address, BluetoothAddressType addressType, byte[] image, byte[] init, bool mayRetry) {
        // Fresh state for this attempt (see MaxAttempts).
        int attempt = Interlocked.Increment(ref attemptNumber);
        byte[] stale;
        while (notifications.TryTake(out stale)) { }
        linkLostAt = -1;
        lastNotificationAt = -1;
        sentBytes = confirmedBytes = notificationCount = 0;
        startSent = false;
        bootloaderVersion = "";
        if (attempt > 1) {
            Trace("attempt " + attempt);
        }

        SetPhase("connecting");
        BluetoothLEDevice device = Await(BluetoothLEDevice.FromBluetoothAddressAsync(address, addressType), "opening the device");
        if (device == null) {
            throw new Exception("Could not open the Bluetooth device.");
        }
        device.ConnectionStatusChanged += (d, o) => {
            if (attempt != attemptNumber) {
                return;
            }
            Trace("event: connection " + d.ConnectionStatus + " (phase " + phase + ")");
            // Before the DFU starts a drop is harmless; at "activate" the bootloader resets on purpose.
            if (d.ConnectionStatus == BluetoothConnectionStatus.Disconnected && linkLostAt < 0 &&
                phase != "connecting" && phase != "activate" && phase != "done") {
                linkLostAt = clock.Elapsed.TotalSeconds;
                notifications.Add(LinkLost);
            }
        };
        device.ConnectionParametersChanged += (d, o) => { if (attempt == attemptNumber) Trace("event: link parameters changed: " + LinkState(d)); };
        device.ConnectionPhyChanged += (d, o) => { if (attempt == attemptNumber) Trace("event: PHY changed: " + LinkState(d)); };
        // The link parameters this process asks Windows for (see RequestLink).
        IDisposable linkRequest = null;
        GattSession session = null;
        // Every GATT service object keeps Windows' link to the half open, even after the session
        // and the device are disposed: all are released in "finally", so that letting go (on a
        // retry) really disconnects and the zmk-sofle bootloader restarts.
        List<GattDeviceService> openServices = new List<GattDeviceService>();
        double started = clock.Elapsed.TotalSeconds;
        try {
            session = Await(GattSession.FromDeviceIdAsync(device.BluetoothDeviceId), "opening a GATT session");
            session.SessionStatusChanged += (s, e) => Trace("event: GATT session " + e.Status + " (" + e.Error + ")");
            session.MaxPduSizeChanged += (s, o) => Trace("event: max PDU size " + s.MaxPduSize);
            session.MaintainConnection = true;

            GattDeviceServicesResult services = null;
            for (int lookup = 1; lookup <= 3; lookup++) {
                services = Await(device.GetGattServicesForUuidAsync(DfuService, BluetoothCacheMode.Uncached), "connecting");
                Trace("DFU service lookup " + lookup + ": " + services.Status + ", " + services.Services.Count + " found");
                openServices.AddRange(services.Services);
                if (services.Status == GattCommunicationStatus.Success && services.Services.Count > 0) {
                    break;
                }
                Thread.Sleep(1000);
            }
            if (services.Status != GattCommunicationStatus.Success || services.Services.Count == 0) {
                throw new Exception("Connected, but the DFU service was not found (" + services.Status + ").");
            }
            GattDeviceService service = services.Services[0];
            bootloaderVersion = ReadBootloaderVersion(device, 30000);
            bool bigPackets = VersionAtLeast(bootloaderVersion, 0, 10);
            Say("Bootloader " + (bootloaderVersion.Length > 0 ? bootloaderVersion : "version unknown"));
            controlPoint = GetCharacteristic(service, ControlPointUuid);
            packet = GetCharacteristic(service, PacketUuid);

            controlPoint.ValueChanged += (s, e) => {
                if (attempt != attemptNumber) {
                    return;
                }
                byte[] value = ToBytes(e.CharacteristicValue);
                lastNotificationAt = clock.Elapsed.TotalSeconds;
                Interlocked.Increment(ref notificationCount);
                // Receipts are logged by ExpectReceipt with their timing; everything else here.
                if (value.Length == 0 || value[0] != OpPacketReceipt) {
                    Trace("notification: " + Hex(value));
                }
                notifications.Add(value);
            };
            Check(Await(controlPoint.WriteClientCharacteristicConfigurationDescriptorAsync(
                            GattClientCharacteristicConfigurationDescriptorValue.Notify), "enabling notifications"),
                  "enable notifications");
            Trace("connected in " + Seconds(started) + ", " + LinkState(device) + ", max PDU " + session.MaxPduSize);

            // 1. Start: image type, then the sizes of SoftDevice, bootloader and application.
            // The stock bootloader skips connection events while it erases (local connection
            // latency, up to half the supervision timeout at a time; bootloader/README.md), and
            // links dropped during the erase. PowerOptimized has the longest timeout (6 s) and the
            // fastest erase (the long interval leaves the flash more time); nothing is sent
            // during the erase, so its long interval costs nothing.
            SetPhase("slow link");
            linkRequest = RequestLink(device, linkRequest, "PowerOptimized", BluetoothLEPreferredConnectionParameters.PowerOptimized, 6000);
            SetPhase("erasing");
            startSent = true;
            WriteControl(OpStartDfu, ImageTypeApplication);
            byte[] sizes = new byte[12];
            BitConverter.GetBytes((uint)image.Length).CopyTo(sizes, 8);
            WritePacket(sizes);
            Say("Erasing ...");
            double erasing = clock.Elapsed.TotalSeconds;
            GattCharacteristic probeTarget = ProbeTarget(device, openServices);
            ManualResetEventSlim eraseDone = new ManualResetEventSlim(false);
            Thread probe = null;
            if (probeTarget != null) {
                probe = new Thread(() => ProbeLoop(probeTarget, eraseDone, attempt));
                probe.IsBackground = true;
                probe.Start();
            }
            try {
                DropTest("erasing", attempt);
                ExpectResponse(OpStartDfu, 90000);
            } finally {
                eraseDone.Set();
                if (probe != null) {
                    probe.Join(12000);
                }
            }
            Say("Erased in " + (int)(clock.Elapsed.TotalSeconds - erasing) + " s.");

            // 2. Init packet (device type, CRC of the image, ...).
            SetPhase("init packet");
            WriteControl(OpInitParams, 0x00);
            for (int i = 0; i < init.Length; i += PacketSize) {
                WritePacket(Slice(init, i, Math.Min(PacketSize, init.Length - i)));
            }
            WriteControl(OpInitParams, 0x01);
            ExpectResponse(OpInitParams, 10000);
            // Back to a fast link for the image (Windows' 15 ms preset).
            SetPhase("fast link");
            linkRequest = RequestLink(device, linkRequest, "ThroughputOptimized", BluetoothLEPreferredConnectionParameters.ThroughputOptimized, 6000);
            Trace("max PDU " + session.MaxPduSize);

            // 3. The image, with a receipt every PacketsPerReceipt packets; the writes of one
            // receipt window are queued together instead of one by one (see ImagePacketSize).
            SetPhase("image");
            int linkMax = Math.Max(PacketSize, Math.Min(244, (session.MaxPduSize - 3) / 4 * 4));
            int chunk = ImagePacketSize > 0 ? Math.Min(ImagePacketSize, linkMax)
                      : (bigPackets ? linkMax : PacketSize);
            if (PacketsPerReceipt == 0) {
                PacketsPerReceipt = chunk > PacketSize ? 8 : 40;
            }
            WriteControl(OpPacketReceiptRequest, (byte)PacketsPerReceipt, 0x00);
            WriteControl(OpReceiveImage);
            Say("Uploading (" + chunk + "-byte packets, " + PacketsPerReceipt + " per receipt) ...");
            double uploadStarted = clock.Elapsed.TotalSeconds;
            int lastPercent = -1;
            int offset = 0;
            int batch = 0;
            int reanchors = 0, lastReanchor = 0;
            List<double> receiptMs = new List<double>();
            while (offset < image.Length) {
                double batchStarted = clock.Elapsed.TotalSeconds;
                List<IAsyncOperation<GattCommunicationStatus>> writes = new List<IAsyncOperation<GattCommunicationStatus>>();
                for (int i = 0; i < PacketsPerReceipt && offset < image.Length; i++) {
                    int length = Math.Min(chunk, image.Length - offset);
                    writes.Add(packet.WriteValueAsync(ToBuffer(Slice(image, offset, length)), GattWriteOption.WriteWithoutResponse));
                    offset += length;
                }
                foreach (IAsyncOperation<GattCommunicationStatus> write in writes) {
                    Check(Await(write, "packet write"), "packet write");
                }
                sentBytes = offset;
                double written = clock.Elapsed.TotalSeconds;
                batch++;
                if (writes.Count == PacketsPerReceipt && offset < image.Length) {
                    ExpectReceipt(offset);
                    double ms = (clock.Elapsed.TotalSeconds - written) * 1000;
                    receiptMs.Add(ms);
                    Trace(string.Format("batch {0}: {1} bytes sent, writes {2:0} ms, receipt {3:0} ms", batch, offset,
                                        (written - batchStarted) * 1000, ms));
                    if (SlowLink(receiptMs, batch, ref reanchors, ref lastReanchor)) {
                        // See SlowLink: a connection update gives the link a new place in
                        // Windows' radio schedule. Nothing is in flight between batches.
                        Say("Slow link (one packet per connection event), asking Windows for a new slot ...");
                        linkRequest = RequestLink(device, linkRequest, "Balanced", BluetoothLEPreferredConnectionParameters.Balanced, 6000);
                        linkRequest = RequestLink(device, linkRequest, "ThroughputOptimized", BluetoothLEPreferredConnectionParameters.ThroughputOptimized, 6000);
                    }
                } else {
                    Trace(string.Format("batch {0}: {1} bytes sent, writes {2:0} ms, no receipt (last batch)", batch, offset,
                                        (written - batchStarted) * 1000));
                }
                if (offset >= image.Length / 2 && offset - writes.Count * chunk < image.Length / 2) {
                    DropTest("image", attempt);
                }
                int percent = (int)(100L * offset / image.Length);
                if (percent / 5 != lastPercent / 5) {
                    Console.Write("\r  " + percent + " %   ");
                    lastPercent = percent;
                }
                if (batch % 40 == 0) {
                    Trace("link: " + LinkState(device));
                }
            }
            Console.WriteLine();
            SetPhase("image end");
            ExpectResponse(OpReceiveImage, 30000);
            double seconds = Math.Max(0.1, clock.Elapsed.TotalSeconds - uploadStarted);
            Say("Uploaded in " + (int)seconds + " s (" + (int)(image.Length / 1024 / seconds) + " KB/s), checking ...");
            if (receiptMs.Count > 0) {
                Trace(string.Format("receipts: {0}, min {1:0} ms, average {2:0} ms, max {3:0} ms", receiptMs.Count,
                                    receiptMs.Min(), receiptMs.Average(), receiptMs.Max()));
            }

            // 4. Check the CRC, then start the new firmware.
            SetPhase("validate");
            WriteControl(OpValidate);
            ExpectResponse(OpValidate, 30000);
            SetPhase("activate");
            try {
                WriteControl(OpActivateAndReset);
            } catch (Exception e) {
                // The bootloader resets right away; a write that reports the lost link is fine.
                Trace("activate write: " + e.Message + " (expected, the bootloader resets)");
            }
            Say("Done: the half restarts with the new firmware.");
        } catch (Exception e) {
            Exception inner = e is AggregateException ? e.InnerException : e;
            Trace("FAILED in phase " + phase + ": " + inner.Message);
            bool recovers = bootloaderVersion.IndexOf(RecoveringBootloaderMarker, StringComparison.OrdinalIgnoreCase) >= 0;
            if (mayRetry && (!startSent || recovers)) {
                Trace("post-mortem: " + sentBytes + " bytes sent, " + confirmedBytes + " confirmed, " + notificationCount +
                      " notifications, link " + (linkLostAt < 0 ? "not lost" : "lost " + Seconds(linkLostAt) + " ago") +
                      "; retrying: " + (startSent ? "this bootloader restarts in update mode when we let go" : "the update had not started"));
                throw new RetryUpload(inner.Message);
            }
            PostMortem(ref device, ref session, address);
            if (startSent && !recovers) {
                throw new Exception(inner.Message + " The stock bootloader (" + (bootloaderVersion.Length > 0 ? bootloaderVersion : "version unknown") +
                                    ") cannot restart the update over Bluetooth after this; install the zmk-sofle bootloader (bootloader/README.md).", inner);
            }
            throw;
        } finally {
            if (linkRequest != null) {
                linkRequest.Dispose();
            }
            controlPoint = null;
            packet = null;
            foreach (GattDeviceService s in openServices) {
                try { s.Dispose(); } catch (Exception) { }
            }
            if (session != null) {
                session.Dispose();
            }
            if (device != null) {
                device.Dispose();
            }
            // Characteristics and buffers are COM objects too: release them now, not at exit.
            GC.Collect();
            GC.WaitForPendingFinalizers();
            GC.Collect();
        }
    }

    // Upload speed is bimodal (bootloader/README.md): when Windows shares its radio with another
    // Bluetooth LE device (a mouse), some connections get a slot of about one packet per
    // connection event for good: every receipt of 8 packets then takes 8-9 events (>= 115 ms on
    // the 15 ms link) instead of 20-70 ms, and the upload twice as long. Where the link sits in
    // Windows' schedule is decided at a connection update, so on that pattern (the last 4 receipts
    // all >= 100 ms) the uploader asks for a different preset and back, at most twice per upload.
    // ZMK_SOFLE_DFU_NO_REANCHOR=1 turns this off (for comparison).
    static bool SlowLink(List<double> receiptMs, int batch, ref int reanchors, ref int lastReanchor) {
        if (reanchors >= 2 || batch - lastReanchor < 4 || receiptMs.Count < 4 ||
            Environment.GetEnvironmentVariable("ZMK_SOFLE_DFU_NO_REANCHOR") == "1") {
            return false;
        }
        if (receiptMs.Skip(receiptMs.Count - 4).Min() < 100) {
            return false;
        }
        reanchors++;
        lastReanchor = batch;
        Trace(string.Format("slow link at batch {0}: last 4 receipts {1} ms", batch,
                            string.Join(", ", receiptMs.Skip(receiptMs.Count - 4).Select(r => r.ToString("0")))));
        return true;
    }

    // Diagnosis of the erase (ZMK_SOFLE_DFU_PROBE=1): during the erase, reads the bootloader's
    // firmware revision every 500 ms and logs how long each answer takes. The SoftDevice answers
    // reads by itself, so the times show how long the half does not listen (the bootloader's
    // local connection latency, see bootloader/README.md), not how busy its DFU code is.
    static GattCharacteristic ProbeTarget(BluetoothLEDevice device, List<GattDeviceService> openServices) {
        if (Environment.GetEnvironmentVariable("ZMK_SOFLE_DFU_PROBE") != "1") {
            return null;
        }
        try {
            GattDeviceServicesResult dis = Await(device.GetGattServicesForUuidAsync(DeviceInformationService, BluetoothCacheMode.Uncached), "probe setup", 5000);
            openServices.AddRange(dis.Services);
            if (dis.Status != GattCommunicationStatus.Success || dis.Services.Count == 0) {
                return null;
            }
            GattCharacteristicsResult chars = Await(dis.Services[0].GetCharacteristicsForUuidAsync(FirmwareRevisionUuid, BluetoothCacheMode.Uncached), "probe setup", 5000);
            return chars.Status == GattCommunicationStatus.Success && chars.Characteristics.Count > 0 ? chars.Characteristics[0] : null;
        } catch (Exception e) {
            Trace("probe: not available (" + e.Message + ")");
            return null;
        }
    }

    static void ProbeLoop(GattCharacteristic target, ManualResetEventSlim done, int attempt) {
        List<double> times = new List<double>();
        int failed = 0;
        while (!done.IsSet && attempt == attemptNumber) {
            double started = clock.Elapsed.TotalSeconds;
            try {
                GattReadResult read = Await(target.ReadValueAsync(BluetoothCacheMode.Uncached), "probe read", 10000);
                double ms = (clock.Elapsed.TotalSeconds - started) * 1000;
                if (read.Status == GattCommunicationStatus.Success) {
                    times.Add(ms);
                    Trace(string.Format("probe: read answered in {0:0} ms", ms));
                } else {
                    failed++;
                    Trace(string.Format("probe: read {0} after {1:0} ms", read.Status, ms));
                }
            } catch (Exception e) {
                failed++;
                Trace(string.Format("probe: read failed after {0:0} ms: {1}", (clock.Elapsed.TotalSeconds - started) * 1000, e.Message));
            }
            done.Wait(500);
        }
        if (times.Count > 0) {
            Trace(string.Format("probe summary: {0} reads, min {1:0} ms, average {2:0} ms, max {3:0} ms, {4} failed",
                                times.Count, times.Min(), times.Average(), times.Max(), failed));
        } else {
            Trace("probe summary: no read answered, " + failed + " failed");
        }
    }

    // Test of the recovery (see MaxAttempts): with ZMK_SOFLE_DFU_DROP_TEST set to "erasing" (2 s into
    // the erase) or "image" (half way through the image), the first attempt fails there and lets
    // go of the link, as if it had dropped. The bootloader sees a disconnect either way.
    static void DropTest(string where, int attempt) {
        if (attempt != 1 || Environment.GetEnvironmentVariable("ZMK_SOFLE_DFU_DROP_TEST") != where) {
            return;
        }
        if (where == "erasing") {
            Thread.Sleep(2000);
        }
        throw new Exception("Test: letting go of the link in the " + where + " step (ZMK_SOFLE_DFU_DROP_TEST).");
    }

    // After a failure: what state is the link in, does the bootloader still answer, does it
    // advertise again once we let go? Logged only; the result stays the failure.
    static void PostMortem(ref BluetoothLEDevice device, ref GattSession session, ulong address) {
        try {
            Trace("post-mortem: phase " + phase + ", " + sentBytes + " bytes sent, " + confirmedBytes +
                  " confirmed by receipts, " + notificationCount + " notifications, last one " +
                  (lastNotificationAt < 0 ? "never" : Seconds(lastNotificationAt) + " ago") + ", link " +
                  (linkLostAt < 0 ? "not lost" : "lost " + Seconds(linkLostAt) + " ago"));
            Trace("post-mortem: connection " + device.ConnectionStatus + ", session " +
                  (session != null ? session.SessionStatus.ToString() : "none") + ", " + LinkState(device));

            // Late answers: the bootloader may only be slow (flash writes falling behind).
            Say("Diagnosing (about 30 s) ...");
            byte[] late;
            int lateCount = 0;
            DateTime until = DateTime.Now.AddSeconds(10);
            while (notifications.TryTake(out late, Math.Max(0, (int)(until - DateTime.Now).TotalMilliseconds))) {
                lateCount++;
                Trace("post-mortem: late notification " + Hex(late));
            }
            Trace("post-mortem: " + lateCount + " notifications in the 10 s after the failure");

            // A plain GATT read: answered means the bootloader's SoftDevice still runs and the
            // link is up (only the DFU stopped); no answer means the link or the chip is gone.
            double readStarted = clock.Elapsed.TotalSeconds;
            string version = ReadBootloaderVersion(device, 5000);
            Trace("post-mortem: GATT read " + (version.Length > 0 ? "answered in " + Seconds(readStarted) + " (" + version + ")" : "not answered within 5 s"));
            Trace("post-mortem: connection " + device.ConnectionStatus + ", " + LinkState(device));
        } catch (Exception e) {
            Trace("post-mortem failed: " + e.Message);
        }
        // Advertising again needs the link closed: the caller disposes it, so watch from here,
        // after releasing what this process holds.
        try {
            if (session != null) {
                session.MaintainConnection = false;
                session.Dispose();
                session = null;
            }
            device.Dispose();
            device = null;
            WatchAdvertising(address, 15);
        } catch (Exception e) {
            Trace("post-mortem advertising check failed: " + e.Message);
        }
    }

    static void WatchAdvertising(ulong address, int seconds) {
        double started = clock.Elapsed.TotalSeconds;
        double firstAt = -1;
        int count = 0;
        short rssi = 0;
        object gate = new object();
        BluetoothLEAdvertisementWatcher watcher = new BluetoothLEAdvertisementWatcher();
        watcher.ScanningMode = BluetoothLEScanningMode.Active;
        watcher.Received += (s, e) => {
            if (e.BluetoothAddress != address) {
                return;
            }
            lock (gate) {
                if (firstAt < 0) {
                    firstAt = clock.Elapsed.TotalSeconds;
                }
                count++;
                rssi = e.RawSignalStrengthInDBm;
            }
        };
        watcher.Start();
        Thread.Sleep(seconds * 1000);
        watcher.Stop();
        lock (gate) {
            Trace(firstAt < 0
                ? "post-mortem: not advertising within " + seconds + " s after the disconnect (bootloader hung, or still connected)"
                : "post-mortem: advertising again " + string.Format("{0:0.0}", firstAt - started) + " s after the disconnect (" + count + " adverts, " + rssi + " dBm): the bootloader is alive");
        }
    }

    // Connection interval (ms), latency (events), supervision timeout (ms) and PHY; Windows 11.
    static string LinkState(BluetoothLEDevice device) {
        try {
            BluetoothLEConnectionParameters p = device.GetConnectionParameters();
            BluetoothLEConnectionPhy phy = device.GetConnectionPhy();
            return string.Format("interval {0:0.00} ms, latency {1}, timeout {2} ms, PHY tx {3} rx {4}",
                                 p.ConnectionInterval * 1.25, p.ConnectionLatency, p.LinkTimeout * 10,
                                 PhyName(phy.TransmitInfo), PhyName(phy.ReceiveInfo));
        } catch (Exception e) {
            return "link state unavailable (" + e.Message + ")";
        }
    }

    static string PhyName(BluetoothLEConnectionPhyInfo info) {
        return info.IsUncoded2MPhy ? "2M" : info.IsCodedPhy ? "coded" : info.IsUncoded1MPhy ? "1M" : "?";
    }

    static void LogAdapter() {
        try {
            BluetoothAdapter adapter = Await(BluetoothAdapter.GetDefaultAsync(), "reading the Bluetooth adapter");
            if (adapter == null) {
                Trace("adapter: none");
                return;
            }
            Trace("adapter: " + FormatAddress(adapter.BluetoothAddress) + ", LE " + adapter.IsLowEnergySupported +
                  ", extended advertising " + adapter.IsExtendedAdvertisingSupported + ", " + adapter.DeviceId);
        } catch (Exception e) {
            Trace("adapter: unavailable (" + e.Message + ")");
        }
    }

    static void OpenLog(string half) {
        try {
            string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "zmk-sofle", "logs");
            Directory.CreateDirectory(dir);
            foreach (FileInfo old in new DirectoryInfo(dir).GetFiles("ble-*.log").OrderByDescending(f => f.LastWriteTime).Skip(49)) {
                old.Delete();
            }
            logPath = Path.Combine(dir, "ble-" + DateTime.Now.ToString("yyyyMMdd-HHmmss") + "-" + half + ".log");
            log = new StreamWriter(logPath) { AutoFlush = true };
            Trace("started " + DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss"));
        } catch (Exception e) {
            Console.Error.WriteLine("No log: " + e.Message);
            log = null;
        }
    }

    static void Trace(string message) {
        lock (logGate) {
            if (log != null) {
                log.WriteLine(string.Format("{0,9:0.000}  {1}", clock.Elapsed.TotalSeconds, message));
            }
        }
    }

    static void Say(string message) {
        Console.WriteLine(message);
        Trace("> " + message);
    }

    static void SayError(string message) {
        Console.Error.WriteLine(message);
        Trace("> " + message);
    }

    static string Seconds(double since) {
        return string.Format("{0:0.000} s", clock.Elapsed.TotalSeconds - since);
    }

    static string Hex(byte[] value) {
        return BitConverter.ToString(value);
    }

    // Firmware revision string of the bootloader's Device Information service, e.g. "0.6.0 ...";
    // "" if it cannot be read.
    static string ReadBootloaderVersion(BluetoothLEDevice device, int timeoutMs) {
        GattDeviceServicesResult dis = null;
        try {
            dis = Await(device.GetGattServicesForUuidAsync(DeviceInformationService, BluetoothCacheMode.Uncached), "reading device information", timeoutMs);
            if (dis.Status != GattCommunicationStatus.Success || dis.Services.Count == 0) {
                return "";
            }
            GattCharacteristicsResult chars = Await(dis.Services[0].GetCharacteristicsForUuidAsync(FirmwareRevisionUuid, BluetoothCacheMode.Uncached), "reading device information", timeoutMs);
            if (chars.Status != GattCommunicationStatus.Success || chars.Characteristics.Count == 0) {
                return "";
            }
            GattReadResult read = Await(chars.Characteristics[0].ReadValueAsync(BluetoothCacheMode.Uncached), "reading the bootloader version", timeoutMs);
            if (read.Status != GattCommunicationStatus.Success) {
                return "";
            }
            return System.Text.Encoding.UTF8.GetString(ToBytes(read.Value)).Trim('\0', ' ');
        } catch (Exception e) {
            Trace("bootloader version read: " + e.Message);
            return "";
        } finally {
            // Would keep the link open (see openServices in Upload).
            if (dis != null) {
                foreach (GattDeviceService s in dis.Services) {
                    try { s.Dispose(); } catch (Exception) { }
                }
            }
        }
    }

    static bool VersionAtLeast(string version, int major, int minor) {
        Match m = Regex.Match(version, "(\\d+)\\.(\\d+)");
        if (!m.Success) {
            return false;
        }
        int ma = int.Parse(m.Groups[1].Value), mi = int.Parse(m.Groups[2].Value);
        return ma > major || (ma == major && mi >= minor);
    }

    // Asks Windows (11) for one of its link parameter presets, replacing the previous request, and
    // waits until the link runs with the preset's supervision timeout (the value that matters
    // here). Returns the new request, which holds the preference until disposed; on failure the
    // previous one, so the upload goes on with whatever the link has.
    static IDisposable RequestLink(BluetoothLEDevice device, IDisposable previous, string name,
                                   BluetoothLEPreferredConnectionParameters preset, int waitMs) {
        double started = clock.Elapsed.TotalSeconds;
        BluetoothLEPreferredConnectionParametersRequest request;
        try {
            request = device.RequestPreferredConnectionParameters(preset);
        } catch (Exception e) {
            Trace("link request " + name + ": not available (" + e.Message + ")");
            return previous;
        }
        Trace("link request " + name + ": " + request.Status);
        if (request.Status != BluetoothLEPreferredConnectionParametersRequestStatus.Success) {
            request.Dispose();
            return previous;
        }
        if (previous != null) {
            previous.Dispose();
        }
        while ((clock.Elapsed.TotalSeconds - started) * 1000 < waitMs) {
            try {
                if (device.GetConnectionParameters().LinkTimeout == preset.LinkTimeout) {
                    Trace("link is " + name + " after " + Seconds(started) + ": " + LinkState(device));
                    return request;
                }
            } catch (Exception) {
                break;
            }
            Thread.Sleep(20);
        }
        Trace("link not " + name + " within " + waitMs + " ms: " + LinkState(device));
        return request;
    }

    static GattCharacteristic GetCharacteristic(GattDeviceService service, Guid uuid) {
        GattCharacteristicsResult result = Await(service.GetCharacteristicsForUuidAsync(uuid, BluetoothCacheMode.Uncached), "reading the DFU service");
        if (result.Status != GattCommunicationStatus.Success || result.Characteristics.Count == 0) {
            throw new Exception("DFU characteristic " + uuid + " not found (" + result.Status + ").");
        }
        return result.Characteristics[0];
    }

    static void WriteControl(params byte[] value) {
        string what = "control point write 0x" + value[0].ToString("X2");
        double started = clock.Elapsed.TotalSeconds;
        GattCommunicationStatus status = Await(controlPoint.WriteValueAsync(ToBuffer(value), GattWriteOption.WriteWithResponse), what);
        Trace("control write " + Hex(value) + ": " + status + " in " + Seconds(started));
        Check(status, what);
    }

    static void WritePacket(byte[] value) {
        Check(Await(packet.WriteValueAsync(ToBuffer(value), GattWriteOption.WriteWithoutResponse), "packet write"),
              "packet write");
    }

    // Waits for a WinRT operation. Completed is a plain delegate property, so no Thread.Sleep
    // polling (15 ms timer steps would make the thousands of packet writes very slow).
    static T Await<T>(IAsyncOperation<T> operation, string what) {
        return Await(operation, what, 30000);
    }

    static T Await<T>(IAsyncOperation<T> operation, string what, int timeoutMs) {
        using (ManualResetEventSlim done = new ManualResetEventSlim(false)) {
            operation.Completed = (op, status) => done.Set();
            if (!done.Wait(timeoutMs)) {
                operation.Cancel();
                throw new TimeoutException("Timed out " + what + ".");
            }
        }
        if (operation.Status == AsyncStatus.Error) {
            throw new Exception(what + " failed: " + operation.ErrorCode.Message, operation.ErrorCode);
        }
        if (operation.Status != AsyncStatus.Completed) {
            throw new Exception(what + " was cancelled.");
        }
        return operation.GetResults();
    }

    static IBuffer ToBuffer(byte[] bytes) {
        DataWriter writer = new DataWriter();
        writer.WriteBytes(bytes);
        return writer.DetachBuffer();
    }

    static void Check(GattCommunicationStatus status, string what) {
        if (status != GattCommunicationStatus.Success) {
            throw new Exception(what + " failed: " + status);
        }
    }

    static byte[] Next(int timeoutMs, string waitingFor) {
        byte[] value;
        if (!notifications.TryTake(out value, timeoutMs)) {
            Trace("timeout after " + timeoutMs + " ms waiting for " + waitingFor);
            throw new TimeoutException("No answer from the bootloader while waiting for " + waitingFor + ".");
        }
        if (value == LinkLost) {
            throw new Exception("The Bluetooth link dropped " + string.Format("{0:0.0}", linkLostAt - phaseStartedAt) +
                                " s into the " + phase + " step, while waiting for " + waitingFor + ".");
        }
        return value;
    }

    static void ExpectResponse(byte request, int timeoutMs) {
        while (true) {
            byte[] n = Next(timeoutMs, "the answer to 0x" + request.ToString("X2"));
            if (n.Length >= 3 && n[0] == OpResponse && n[1] == request) {
                if (n[2] != 0x01) {
                    throw new Exception("The bootloader rejected step 0x" + request.ToString("X2") + " with code " + n[2] + " (" + ResponseText(n[2]) + ").");
                }
                return;
            }
            // Late packet receipts are harmless; anything else is unexpected but not fatal.
            Trace("ignored while waiting for the answer to 0x" + request.ToString("X2") + ": " + Hex(n));
        }
    }

    static void ExpectReceipt(int sent) {
        while (true) {
            byte[] n = Next(10000, "a packet receipt");
            if (n.Length >= 5 && n[0] == OpPacketReceipt) {
                uint received = BitConverter.ToUInt32(n, 1);
                confirmedBytes = (int)received;
                if (received != sent) {
                    throw new Exception("The bootloader received " + received + " bytes, " + sent + " were sent.");
                }
                return;
            }
            Trace("ignored while waiting for a receipt: " + Hex(n));
            if (n.Length >= 3 && n[0] == OpResponse && n[2] != 0x01) {
                throw new Exception("The bootloader stopped the upload with code " + n[2] + " (" + ResponseText(n[2]) + ").");
            }
        }
    }

    static string ResponseText(byte code) {
        switch (code) {
            case 2: return "invalid state";
            case 3: return "not supported";
            case 4: return "data size exceeds limit";
            case 5: return "CRC error";
            case 6: return "operation failed";
            default: return "unknown";
        }
    }

    static byte[] Slice(byte[] data, int offset, int count) {
        byte[] part = new byte[count];
        System.Buffer.BlockCopy(data, offset, part, 0, count);
        return part;
    }

    static byte[] ToBytes(IBuffer buffer) {
        byte[] bytes = new byte[buffer.Length];
        DataReader.FromBuffer(buffer).ReadBytes(bytes);
        return bytes;
    }
}

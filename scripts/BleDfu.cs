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
    //   0.10.0) until it is in flash. The bootloader confirms a batch once it has queued it,
    //   not once it is written, so a batch may still be in those buffers when the next one
    //   arrives: at most half the buffers per batch can never overflow them.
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

    public static int Main(string[] args) {
        if (args.Length < 1) {
            Console.Error.WriteLine("Usage: BleDfu.exe <package.zip> [scan seconds]");
            return 2;
        }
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
            Console.WriteLine("Firmware: " + image.Length / 1024 + " KB");

            ulong address;
            BluetoothAddressType addressType;
            if (!Scan(scanSeconds, out address, out addressType)) {
                Console.Error.WriteLine("No keyboard half in Bluetooth update mode found within " + scanSeconds + " s.");
                return 1;
            }
            if (half.Length > 0 && !IsExpectedHalf(address, half, halvesFile)) {
                return 3;
            }
            Upload(address, addressType, image, init);
            return 0;
        } catch (Exception e) {
            Exception inner = e is AggregateException ? e.InnerException : e;
            Console.Error.WriteLine("Failed: " + inner.Message);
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
            Console.WriteLine("Recognised as the " + half + " half.");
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

    // Finds the strongest device advertising the DFU service (the bootloader calls itself "AdaDFU").
    static bool Scan(int seconds, out ulong address, out BluetoothAddressType addressType) {
        Console.WriteLine("Looking for a half in Bluetooth update mode ...");
        object gate = new object();
        bool found = false;
        ulong bestAddress = 0;
        BluetoothAddressType bestType = BluetoothAddressType.Random;
        short bestRssi = short.MinValue;
        string bestName = "";
        DateTime firstSeen = DateTime.MaxValue;

        BluetoothLEAdvertisementWatcher watcher = new BluetoothLEAdvertisementWatcher();
        watcher.ScanningMode = BluetoothLEScanningMode.Active;
        watcher.Received += (s, e) => {
            string name = e.Advertisement.LocalName ?? "";
            bool isDfu = e.Advertisement.ServiceUuids.Contains(DfuService) || name.IndexOf("DFU", StringComparison.OrdinalIgnoreCase) >= 0;
            if (!isDfu) {
                return;
            }
            lock (gate) {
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
            Console.WriteLine("Found " + (bestName.Length > 0 ? bestName : "DFU device") + " (" + FormatAddress(bestAddress) + ", " + bestRssi + " dBm)");
        }
        return found;
    }

    static string FormatAddress(ulong a) {
        string hex = a.ToString("X12");
        return string.Join(":", Enumerable.Range(0, 6).Select(i => hex.Substring(i * 2, 2)));
    }

    static void Upload(ulong address, BluetoothAddressType addressType, byte[] image, byte[] init) {
        BluetoothLEDevice device = Await(BluetoothLEDevice.FromBluetoothAddressAsync(address, addressType), "opening the device");
        if (device == null) {
            throw new Exception("Could not open the Bluetooth device.");
        }
        IDisposable fastConnection = RequestFastConnection(device);
        GattSession session = null;
        try {
            session = Await(GattSession.FromDeviceIdAsync(device.BluetoothDeviceId), "opening a GATT session");
            session.MaintainConnection = true;

            GattDeviceServicesResult services = null;
            for (int attempt = 1; attempt <= 3; attempt++) {
                services = Await(device.GetGattServicesForUuidAsync(DfuService, BluetoothCacheMode.Uncached), "connecting");
                if (services.Status == GattCommunicationStatus.Success && services.Services.Count > 0) {
                    break;
                }
                Thread.Sleep(1000);
            }
            if (services.Status != GattCommunicationStatus.Success || services.Services.Count == 0) {
                throw new Exception("Connected, but the DFU service was not found (" + services.Status + ").");
            }
            GattDeviceService service = services.Services[0];
            string bootloaderVersion = ReadBootloaderVersion(device);
            bool bigPackets = VersionAtLeast(bootloaderVersion, 0, 10);
            Console.WriteLine("Bootloader " + (bootloaderVersion.Length > 0 ? bootloaderVersion : "version unknown"));
            controlPoint = GetCharacteristic(service, ControlPointUuid);
            packet = GetCharacteristic(service, PacketUuid);

            controlPoint.ValueChanged += (s, e) => notifications.Add(ToBytes(e.CharacteristicValue));
            Check(Await(controlPoint.WriteClientCharacteristicConfigurationDescriptorAsync(
                            GattClientCharacteristicConfigurationDescriptorValue.Notify), "enabling notifications"),
                  "enable notifications");

            // 1. Start: image type, then the sizes of SoftDevice, bootloader and application.
            WriteControl(OpStartDfu, ImageTypeApplication);
            byte[] sizes = new byte[12];
            BitConverter.GetBytes((uint)image.Length).CopyTo(sizes, 8);
            WritePacket(sizes);
            Console.WriteLine("Erasing ...");
            ExpectResponse(OpStartDfu, 60000);

            // 2. Init packet (device type, CRC of the image, ...).
            WriteControl(OpInitParams, 0x00);
            for (int i = 0; i < init.Length; i += PacketSize) {
                WritePacket(Slice(init, i, Math.Min(PacketSize, init.Length - i)));
            }
            WriteControl(OpInitParams, 0x01);
            ExpectResponse(OpInitParams, 10000);

            // 3. The image, with a receipt every PacketsPerReceipt packets; the writes of one
            // receipt window are queued together instead of one by one (see ImagePacketSize).
            int linkMax = Math.Max(PacketSize, Math.Min(244, (session.MaxPduSize - 3) / 4 * 4));
            int chunk = ImagePacketSize > 0 ? Math.Min(ImagePacketSize, linkMax)
                      : (bigPackets ? linkMax : PacketSize);
            if (PacketsPerReceipt == 0) {
                PacketsPerReceipt = chunk > PacketSize ? 8 : 40;
            }
            WriteControl(OpPacketReceiptRequest, (byte)PacketsPerReceipt, 0x00);
            WriteControl(OpReceiveImage);
            Console.WriteLine("Uploading (" + chunk + "-byte packets, " + PacketsPerReceipt + " per receipt) ...");
            DateTime started = DateTime.Now;
            int lastPercent = -1;
            int offset = 0;
            while (offset < image.Length) {
                List<IAsyncOperation<GattCommunicationStatus>> writes = new List<IAsyncOperation<GattCommunicationStatus>>();
                for (int i = 0; i < PacketsPerReceipt && offset < image.Length; i++) {
                    int length = Math.Min(chunk, image.Length - offset);
                    writes.Add(packet.WriteValueAsync(ToBuffer(Slice(image, offset, length)), GattWriteOption.WriteWithoutResponse));
                    offset += length;
                }
                foreach (IAsyncOperation<GattCommunicationStatus> write in writes) {
                    Check(Await(write, "packet write"), "packet write");
                }
                if (writes.Count == PacketsPerReceipt && offset < image.Length) {
                    ExpectReceipt(offset);
                }
                int percent = (int)(100L * offset / image.Length);
                if (percent / 5 != lastPercent / 5) {
                    Console.Write("\r  " + percent + " %   ");
                    lastPercent = percent;
                }
            }
            Console.WriteLine();
            ExpectResponse(OpReceiveImage, 30000);
            double seconds = Math.Max(0.1, (DateTime.Now - started).TotalSeconds);
            Console.WriteLine("Uploaded in " + (int)seconds + " s (" + (int)(image.Length / 1024 / seconds) + " KB/s), checking ...");

            // 4. Check the CRC, then start the new firmware.
            WriteControl(OpValidate);
            ExpectResponse(OpValidate, 30000);
            try {
                WriteControl(OpActivateAndReset);
            } catch (Exception) {
                // The bootloader resets right away; a write that reports the lost link is fine.
            }
            Console.WriteLine("Done: the half restarts with the new firmware.");
        } finally {
            if (fastConnection != null) {
                fastConnection.Dispose();
            }
            if (session != null) {
                session.Dispose();
            }
            device.Dispose();
        }
    }

    // Firmware revision string of the bootloader's Device Information service, e.g. "0.6.0 ...";
    // "" if it cannot be read.
    static string ReadBootloaderVersion(BluetoothLEDevice device) {
        try {
            GattDeviceServicesResult dis = Await(device.GetGattServicesForUuidAsync(DeviceInformationService, BluetoothCacheMode.Uncached), "reading device information");
            if (dis.Status != GattCommunicationStatus.Success || dis.Services.Count == 0) {
                return "";
            }
            GattCharacteristicsResult chars = Await(dis.Services[0].GetCharacteristicsForUuidAsync(FirmwareRevisionUuid, BluetoothCacheMode.Uncached), "reading device information");
            if (chars.Status != GattCommunicationStatus.Success || chars.Characteristics.Count == 0) {
                return "";
            }
            GattReadResult read = Await(chars.Characteristics[0].ReadValueAsync(BluetoothCacheMode.Uncached), "reading the bootloader version");
            if (read.Status != GattCommunicationStatus.Success) {
                return "";
            }
            return System.Text.Encoding.UTF8.GetString(ToBytes(read.Value)).Trim('\0', ' ');
        } catch (Exception) {
            return "";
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

    // Windows 11 can shorten the connection interval for bulk transfers; older versions keep
    // their default (the upload still works, only slower).
    static IDisposable RequestFastConnection(BluetoothLEDevice device) {
        try {
            BluetoothLEPreferredConnectionParametersRequest request =
                device.RequestPreferredConnectionParameters(BluetoothLEPreferredConnectionParameters.ThroughputOptimized);
            if (request.Status != BluetoothLEPreferredConnectionParametersRequestStatus.Success) {
                Console.WriteLine("Fast connection not granted (" + request.Status + ").");
            }
            return request;
        } catch (Exception e) {
            Console.WriteLine("Fast connection not available: " + e.Message);
            return null;
        }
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
        Check(Await(controlPoint.WriteValueAsync(ToBuffer(value), GattWriteOption.WriteWithResponse), what), what);
    }

    static void WritePacket(byte[] value) {
        Check(Await(packet.WriteValueAsync(ToBuffer(value), GattWriteOption.WriteWithoutResponse), "packet write"),
              "packet write");
    }

    // Waits for a WinRT operation. Completed is a plain delegate property, so no Thread.Sleep
    // polling (15 ms timer steps would make the thousands of packet writes very slow).
    static T Await<T>(IAsyncOperation<T> operation, string what) {
        using (ManualResetEventSlim done = new ManualResetEventSlim(false)) {
            operation.Completed = (op, status) => done.Set();
            if (!done.Wait(30000)) {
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
            throw new TimeoutException("No answer from the bootloader while waiting for " + waitingFor + ".");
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
        }
    }

    static void ExpectReceipt(int sent) {
        while (true) {
            byte[] n = Next(10000, "a packet receipt");
            if (n.Length >= 5 && n[0] == OpPacketReceipt) {
                uint received = BitConverter.ToUInt32(n, 1);
                if (received != sent) {
                    throw new Exception("The bootloader received " + received + " bytes, " + sent + " were sent.");
                }
                return;
            }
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

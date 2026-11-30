// Stand-in for the C# host when the web app runs in a normal browser: sample data, so the UI can
// be styled without the app or the keyboard.

import type { Host } from "./host";
import type { DeviceInfo, DeviceStatus, Request } from "./types";

export function createMockHost(): Host {
  const handlers = new Map<string, ((data: unknown) => void)[]>();
  let connected = false;
  let left = 73;
  const right = 100;

  const info: DeviceInfo = {
    protocolVersion: 1,
    name: "Eyelash Sofle",
    serialNumber: "uzh00Z1MvSw=",
    left: { zmkVersion: "0.3.0", commit: "4a3afc09e1d2" },
    right: { zmkVersion: "", commit: "4a3afc09e1d2" },
  };

  const status = (): DeviceStatus => ({
    left: { connected: true, batteryPercent: left },
    right: { connected: true, batteryPercent: right },
    output: "OUTPUT_USB",
    bleProfile: 0,
    bleProfileConnected: true,
    usbPowered: true,
  });

  const delay = (ms: number) => new Promise((r) => setTimeout(r, ms));

  return {
    isMock: true,
    async call<T>(method: string, params?: unknown): Promise<T> {
      await delay(method === "connect" ? 700 : 60);
      switch (method) {
        case "connect":
          connected = true;
          return { description: "USB (COM10) · mock data" } as T;
        case "disconnect":
          connected = false;
          return undefined as T;
        case "rpc": {
          if (!connected) throw new Error("Not connected.");
          const req = (params as { request: Request }).request;
          left = Math.max(5, left - (Math.random() < 0.2 ? 1 : 0));
          if (req.device?.getInfo) return { requestId: 0, device: { getInfo: info } } as T;
          if (req.device?.getStatus) return { requestId: 0, device: { getStatus: status() } } as T;
          throw new Error("The mock host does not know this request.");
        }
        default:
          throw new Error(`Unknown host method ${method}`);
      }
    },
    on(event, handler) {
      handlers.set(event, [...(handlers.get(event) ?? []), handler]);
    },
  };
}

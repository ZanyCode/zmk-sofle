// Connection and device state shared by the pages.

import { host } from "./host";
import type { ConnectionPreference, DeviceInfo, DeviceStatus, Request, RequestResponse } from "./types";

const STATUS_INTERVAL_MS = 5000;

type ConnectionState = "disconnected" | "connecting" | "connected";

class Keyboard {
  state = $state<ConnectionState>("disconnected");
  description = $state("");
  error = $state<string | null>(null);
  preference = $state<ConnectionPreference>("auto");
  info = $state<DeviceInfo | null>(null);
  status = $state<DeviceStatus | null>(null);

  #timer: ReturnType<typeof setInterval> | undefined;

  constructor() {
    host.on("disconnected", (data) => {
      this.#stopPolling();
      this.state = "disconnected";
      this.error = (data as { reason?: string })?.reason ?? "The keyboard disconnected.";
    });
  }

  get isMock() {
    return host.isMock;
  }

  async rpc(request: Request): Promise<RequestResponse> {
    return host.call<RequestResponse>("rpc", { request });
  }

  async connect() {
    this.state = "connecting";
    this.error = null;
    try {
      const result = await host.call<{ description: string }>("connect", { preference: this.preference });
      this.description = result.description;
      this.state = "connected";
      await this.refresh(true);
      this.#timer = setInterval(() => this.refresh(!this.info?.right), STATUS_INTERVAL_MS);
    } catch (e) {
      this.state = "disconnected";
      this.error = (e as Error).message;
    }
  }

  async disconnect() {
    this.#stopPolling();
    await host.call("disconnect");
    this.state = "disconnected";
  }

  async refresh(includeInfo = false) {
    if (this.state !== "connected") return;
    try {
      if (includeInfo) {
        this.info = (await this.rpc({ device: { getInfo: true } })).device?.getInfo ?? null;
      }
      this.status = (await this.rpc({ device: { getStatus: true } })).device?.getStatus ?? null;
      this.error = null;
    } catch (e) {
      this.error = (e as Error).message;
    }
  }

  #stopPolling() {
    clearInterval(this.#timer);
    this.#timer = undefined;
  }
}

export const keyboard = new Keyboard();

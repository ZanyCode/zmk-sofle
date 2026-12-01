// Firmware update from the app: the host runs scripts/build.ps1 (optional) and
// scripts/update.ps1, which restart each half into its bootloader and upload the new firmware
// (nobody touches the keyboard). The app lets go of the keyboard meanwhile and reconnects after.
// One instance for the whole app: the dialog lives in App.svelte, so it survives the disconnect.

import { host } from "./host";
import { keyboard } from "./keyboard.svelte";

export interface FirmwareInfo {
  repo: string;
  /** The checkout's commit (12 hex digits); null without git. */
  head: string | null;
  /** When the firmware files were built; null: not built yet. */
  left: string | null;
  right: string | null;
}

export type UpdateHalf = "both" | "left" | "right";

const MAX_LINES = 400;

/** A firmware commit as the keyboard reports it, comparable with the checkout's ("-dirty" means nothing). */
export const shortCommit = (c: string | undefined | null) => (c ?? "").replace(/-dirty$/, "").slice(0, 12);

class FirmwareUpdate {
  open = $state(false);
  info = $state<FirmwareInfo | null>(null);
  infoError = $state<string | null>(null);

  build = $state(true);
  half = $state<UpdateHalf>("both");
  bluetooth = $state(false);

  phase = $state<"setup" | "running" | "done">("setup");
  step = $state("");
  lines = $state<string[]>([]);
  result = $state<{ ok: boolean; cancelled: boolean; error: string | null } | null>(null);
  started = $state(0);
  now = $state(0);

  constructor() {
    host.on("updateStep", (d) => {
      this.step = (d as { step: string }).step;
      this.lines = [...this.lines, `── ${this.step} ──`];
    });
    host.on("updateOutput", (d) => {
      this.lines = [...this.lines, (d as { line: string }).line].slice(-MAX_LINES);
    });
    host.on("updateDone", (d) => {
      this.result = d as FirmwareUpdate["result"];
      this.phase = "done";
      keyboard.connect();
    });
  }

  /** The keyboard runs another commit than this checkout. */
  get behind(): boolean {
    const head = this.info?.head;
    if (!head) return false;
    return [keyboard.info?.left?.commit, keyboard.info?.right?.commit].some((c) => c && shortCommit(c) !== head.slice(0, 12));
  }

  /** update.ps1's log file, from its last "Log: ..." line. */
  get logFile(): string | undefined {
    return this.lines.findLast((l) => /^Log: /.test(l.trim()))?.trim().slice(5);
  }

  async show() {
    if (this.phase === "done") this.phase = "setup";
    this.open = true;
    if (this.phase === "running") return;
    try {
      this.info = await host.call<FirmwareInfo>("firmwareInfo");
      this.infoError = null;
    } catch (e) {
      this.info = null;
      this.infoError = (e as Error).message;
    }
  }

  async start() {
    this.lines = [];
    this.result = null;
    this.step = "";
    this.phase = "running";
    this.started = this.now = Date.now();
    const timer = setInterval(() => {
      this.now = Date.now();
      if (this.phase !== "running") clearInterval(timer);
    }, 1000);
    try {
      if (keyboard.state === "connected") await keyboard.disconnect();
      await host.call("startUpdate", { build: this.build, half: this.half, bluetooth: this.bluetooth });
    } catch (e) {
      this.result = { ok: false, cancelled: false, error: (e as Error).message };
      this.phase = "done";
      await keyboard.connect();
    }
  }

  cancel() {
    host.call("cancelUpdate").catch(() => {});
  }
}

export const firmwareUpdate = new FirmwareUpdate();

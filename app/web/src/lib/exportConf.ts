// Export of the device settings to config/eyelash_sofle.conf: each setting is a Kconfig option.
// An option the file sets is rewritten in place (comments and order stay); one it does not set is
// added at the end, only when the keyboard's value differs from what the firmware was built with.
// An unchanged keyboard leaves the file as it is.

import type { Settings, SettingsFeatures } from "./types";

type Feature = keyof Pick<SettingsFeatures, "sleep" | "underglow" | "backlight" | "battery">;

interface Option {
  key: keyof Settings;
  kconfig: string;
  value: (v: number | boolean) => string;
  feature?: Feature;
}

const num = (v: number | boolean) => String(v);
const yn = (v: number | boolean) => (v ? "y" : "n");

const OPTIONS: Option[] = [
  { key: "idleSeconds", kconfig: "CONFIG_ZMK_IDLE_TIMEOUT", value: (v) => String(Number(v) * 1000) },
  { key: "sleepMinutes", kconfig: "CONFIG_ZMK_IDLE_SLEEP_TIMEOUT", value: (v) => String(Number(v) * 60000), feature: "sleep" },
  { key: "debouncePressMs", kconfig: "CONFIG_ZMK_KSCAN_DEBOUNCE_PRESS_MS", value: num },
  { key: "debounceReleaseMs", kconfig: "CONFIG_ZMK_KSCAN_DEBOUNCE_RELEASE_MS", value: num },
  { key: "batteryIntervalSeconds", kconfig: "CONFIG_ZMK_BATTERY_REPORT_INTERVAL", value: num, feature: "battery" },
  { key: "batteryBarMs", kconfig: "CONFIG_ZMK_RGB_UNDERGLOW_BATTERY_BAR_MS", value: num, feature: "underglow" },
  { key: "underglowOffIdle", kconfig: "CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_IDLE", value: yn, feature: "underglow" },
  { key: "underglowOffBattery", kconfig: "CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB", value: yn, feature: "underglow" },
  { key: "underglowBrightnessMin", kconfig: "CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN", value: num, feature: "underglow" },
  { key: "underglowBrightnessMax", kconfig: "CONFIG_ZMK_RGB_UNDERGLOW_BRT_MAX", value: num, feature: "underglow" },
  { key: "underglowHueStep", kconfig: "CONFIG_ZMK_RGB_UNDERGLOW_HUE_STEP", value: num, feature: "underglow" },
  { key: "underglowSaturationStep", kconfig: "CONFIG_ZMK_RGB_UNDERGLOW_SAT_STEP", value: num, feature: "underglow" },
  { key: "underglowBrightnessStep", kconfig: "CONFIG_ZMK_RGB_UNDERGLOW_BRT_STEP", value: num, feature: "underglow" },
  { key: "backlightOffIdle", kconfig: "CONFIG_ZMK_BACKLIGHT_AUTO_OFF_IDLE", value: yn, feature: "backlight" },
  { key: "backlightOffBattery", kconfig: "CONFIG_ZMK_BACKLIGHT_AUTO_OFF_USB", value: yn, feature: "backlight" },
  { key: "backlightBrightnessStep", kconfig: "CONFIG_ZMK_BACKLIGHT_BRT_STEP", value: num, feature: "backlight" },
];

const ADDED_HEADER = "# Device settings from the management app";

export interface ConfExport {
  text: string;
  /** Options rewritten or added. */
  changed: string[];
  warnings: string[];
}

/** `text` with LF line ends. */
export function exportConf(text: string, current: Settings, defaults: Settings, features: SettingsFeatures): ConfExport {
  const changed: string[] = [];
  const warnings: string[] = [];
  const added: string[] = [];

  for (const o of OPTIONS) {
    if (o.feature && !features[o.feature]) continue;
    const v = current[o.key];
    if (o.key === "sleepMinutes" && v === 0) {
      if (defaults.sleepMinutes !== 0)
        warnings.push("“Never sleep” has no .conf value (only removing sleep from the firmware): the file keeps its sleep time.");
      continue;
    }
    const value = o.value(v);
    const re = new RegExp(`^${o.kconfig}=(.*)$`, "m");
    const m = re.exec(text);
    if (m) {
      if (m[1].trim() !== value) {
        text = text.slice(0, m.index) + `${o.kconfig}=${value}` + text.slice(m.index + m[0].length);
        changed.push(o.kconfig);
      }
    } else if (v !== defaults[o.key]) {
      added.push(`${o.kconfig}=${value}`);
      changed.push(o.kconfig);
    }
  }

  if (added.length) {
    if (!text.includes(ADDED_HEADER)) text = text.replace(/\n*$/, "\n\n" + ADDED_HEADER + "\n");
    text = text.replace(/\n*$/, "\n") + added.join("\n") + "\n";
  }
  return { text, changed, warnings };
}

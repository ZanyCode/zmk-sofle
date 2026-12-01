// Mock device settings (zmk.settings): the values of config/eyelash_sofle.conf, the firmware's
// range checks, a right half that follows, lighting state and five Bluetooth profiles.

import type { Backlight, GetSettingsResponse, Profile, ProfilesResponse, Settings, SettingsRequest, SettingsResponse, SettingsResult, Underglow } from "./types";

const DEFAULTS: Settings = {
  idleSeconds: 300,
  sleepMinutes: 60,
  debouncePressMs: 8,
  debounceReleaseMs: 8,
  batteryIntervalSeconds: 60,
  batteryBarMs: 5000,
  underglowOffIdle: true,
  underglowOffBattery: true,
  underglowBrightnessMin: 0,
  underglowBrightnessMax: 90,
  underglowHueStep: 10,
  underglowSaturationStep: 10,
  underglowBrightnessStep: 10,
  backlightOffIdle: false,
  backlightOffBattery: false,
  backlightBrightnessStep: 20,
};

const copy = <T>(x: T): T => JSON.parse(JSON.stringify(x));

/** The firmware's checks (device_config.c). */
export function validSettings(s: Settings): SettingsResult {
  const between = (v: number, lo: number, hi: number) => Number.isInteger(v) && v >= lo && v <= hi;
  if (!(s.idleSeconds === 0 || between(s.idleSeconds, 5, 65535))) return "SET_ERR_INVALID";
  if (!between(s.sleepMinutes, 0, 1440)) return "SET_ERR_INVALID";
  if (!between(s.batteryIntervalSeconds, 5, 3600) || !between(s.batteryBarMs, 0, 30000)) return "SET_ERR_INVALID";
  if (!between(s.debouncePressMs, 0, 100) || !between(s.debounceReleaseMs, 0, 100)) return "SET_ERR_INVALID";
  if (!between(s.underglowBrightnessMax, 0, 100) || !between(s.underglowBrightnessMin, 0, s.underglowBrightnessMax)) return "SET_ERR_INVALID";
  if (!between(s.underglowHueStep, 1, 180) || !between(s.underglowSaturationStep, 1, 100)) return "SET_ERR_INVALID";
  if (!between(s.underglowBrightnessStep, 1, 100) || !between(s.backlightBrightnessStep, 1, 100)) return "SET_ERR_INVALID";
  return "SET_OK";
}

export function createMockSettings() {
  let saved = copy(DEFAULTS);
  let current = copy(DEFAULTS);
  let right = copy(DEFAULTS);
  let underglow: Underglow = { on: false, effect: 3, hue: 160, saturation: 100, brightness: 100, speed: 1 };
  let backlight: Backlight = { on: true, brightness: 100 };
  let output: ProfilesResponse["output"] = "OUTPUT_USB";
  let active = 0;
  const profiles: Profile[] = [
    { index: 0, name: "Work laptop", paired: true, connected: true, address: "C8:3A:1B:22:90:4F" },
    { index: 1, name: "", paired: true, connected: false, address: "5E:01:77:A3:0C:12" },
    { index: 2, name: "", paired: false, connected: false, address: "" },
    { index: 3, name: "", paired: false, connected: false, address: "" },
    { index: 4, name: "", paired: false, connected: false, address: "" },
  ];

  const follow = () => setTimeout(() => (right = copy(current)), 150);

  return {
    get unsaved() {
      return JSON.stringify(current) !== JSON.stringify(saved);
    },
    save() {
      saved = copy(current);
    },
    discard() {
      current = copy(saved);
      follow();
    },
    reset() {
      saved = copy(DEFAULTS);
      current = copy(DEFAULTS);
      follow();
    },
    handle(req: SettingsRequest, unsaved: () => void): SettingsResponse {
      if (req.getSettings) {
        const r: GetSettingsResponse = {
          current: copy(current), defaults: copy(DEFAULTS), right: copy(right),
          underglow: copy(underglow), backlight: copy(backlight),
          features: { sleep: true, underglow: true, backlight: true, battery: true, split: true, underglowEffects: 4 },
        };
        return { getSettings: r };
      }
      if (req.setSettings) {
        const code = validSettings(req.setSettings);
        if (code === "SET_OK") {
          current = copy(req.setSettings);
          follow();
          unsaved();
        }
        return { setSettings: code };
      }
      if (req.setUnderglow) {
        const u = req.setUnderglow;
        const ok = u.hue < 360 && u.saturation <= 100 && u.brightness <= 100 && u.speed >= 1 && u.speed <= 5 && u.effect < 4;
        if (ok) underglow = copy(u);
        return { setUnderglow: ok ? "SET_OK" : "SET_ERR_INVALID" };
      }
      if (req.setBacklight) {
        const ok = req.setBacklight.brightness <= 100;
        if (ok) backlight = copy(req.setBacklight);
        return { setBacklight: ok ? "SET_OK" : "SET_ERR_INVALID" };
      }
      if (req.getProfiles) {
        return { getProfiles: { profiles: profiles.map((p) => ({ ...p, connected: p.connected && p.index === active })), active, output, usbReady: true } };
      }
      if (req.selectProfile !== undefined) {
        if (req.selectProfile >= profiles.length) return { selectProfile: "SET_ERR_INVALID" };
        active = req.selectProfile;
        return { selectProfile: "SET_OK" };
      }
      if (req.clearProfile !== undefined) {
        const p = profiles[req.clearProfile];
        if (!p) return { clearProfile: "SET_ERR_INVALID" };
        Object.assign(p, { name: "", paired: false, connected: false, address: "" });
        return { clearProfile: "SET_OK" };
      }
      if (req.renameProfile) {
        const p = profiles[req.renameProfile.index];
        if (!p) return { renameProfile: "SET_ERR_INVALID" };
        p.name = req.renameProfile.name.slice(0, 14);
        return { renameProfile: "SET_OK" };
      }
      if (req.selectOutput) {
        output = req.selectOutput;
        return { selectOutput: "SET_OK" };
      }
      throw new Error("The mock host does not know this settings request.");
    },
  };
}

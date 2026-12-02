// The protocol's messages as the host passes them: protobuf JSON (Google.Protobuf JsonFormatter,
// default values included), so field names are camelCase, enums are their names, bytes base64.
// Keep in sync with zmk/app/proto/zmk/*.proto.

export interface FirmwareVersion {
  zmkVersion: string;
  commit: string;
}

export interface DeviceInfo {
  protocolVersion: number;
  name: string;
  serialNumber: string;
  left?: FirmwareVersion | null;
  /** Missing until the right half has connected since the left half started. */
  right?: FirmwareVersion | null;
}

export type Output = "OUTPUT_NONE" | "OUTPUT_USB" | "OUTPUT_BLE";

export interface Half {
  connected: boolean;
  batteryPercent: number;
  /** 0 or missing while unknown. */
  batteryMillivolts?: number;
}

export interface DeviceStatus {
  left?: Half | null;
  right?: Half | null;
  output: Output;
  bleProfile: number;
  bleProfileConnected: boolean;
  usbPowered: boolean;
}

// keymap.proto

export interface KeyPhysicalAttrs {
  /** Size and position in 1/100 key units, rotation in 1/100 degrees around (rx, ry). */
  width: number;
  height: number;
  x: number;
  y: number;
  r: number;
  rx: number;
  ry: number;
}

export interface PhysicalLayout {
  name: string;
  keys: KeyPhysicalAttrs[];
}

export interface PhysicalLayouts {
  activeLayoutIndex: number;
  layouts: PhysicalLayout[];
}

export interface Binding {
  behaviorId: number;
  param1: number;
  param2: number;
}

export interface Layer {
  /** Stable id; active-layer bitmasks use it, not the position in the list. */
  id: number;
  name: string;
  bindings: Binding[];
  /** One per encoder; behaviorId 0 falls through to the layers below. */
  sensorBindings: Binding[];
}

export interface Keymap {
  layers: Layer[];
  availableLayers: number;
  maxLayerNameLength: number;
}

// behaviors.proto

export interface ParameterValue {
  name: string;
  nil?: object;
  constant?: number;
  range?: { min: number; max: number };
  hidUsage?: { keyboardMax: number; consumerMax: number };
  layerId?: object;
}

export interface ParameterSet {
  param1: ParameterValue[];
  param2: ParameterValue[];
}

export interface BehaviorDetails {
  id: number;
  displayName: string;
  metadata: ParameterSet[];
  /** Devicetree node label as the .keymap writes it ("hm_l", "kp"). */
  label: string;
  /** "behavior-hold-tap", "behavior-key-press", ... */
  type: string;
  /** Its settings can be changed at runtime (hold-taps, mod-morphs, macros, ...). */
  configurable?: boolean;
  /** A free slot: a spare instance the app takes for a new behavior. */
  slot?: boolean;
  /** False only for a free slot nobody took yet. */
  inUse?: boolean;
  /** Differs from the firmware (settings, name, or a slot in use). */
  customized?: boolean;
  /** The name given in the app; empty: displayName. */
  name?: string;
}

// Runtime behavior configuration (behaviors.proto, phase 3).

export interface ConfigBinding {
  behaviorId: number;
  param1: number;
  param2: number;
}

export type HoldTapFlavor =
  | "HOLD_TAP_FLAVOR_HOLD_PREFERRED"
  | "HOLD_TAP_FLAVOR_BALANCED"
  | "HOLD_TAP_FLAVOR_TAP_PREFERRED"
  | "HOLD_TAP_FLAVOR_TAP_UNLESS_INTERRUPTED";

export interface HoldTapConfig {
  tappingTermMs: number;
  /** -1: off. */
  quickTapMs: number;
  /** -1: off. */
  requirePriorIdleMs: number;
  flavor: HoldTapFlavor;
  holdWhileUndecided: boolean;
  holdWhileUndecidedLinger: boolean;
  retroTap: boolean;
  holdTriggerOnRelease: boolean;
  holdBehaviorId: number;
  tapBehaviorId: number;
  holdTriggerKeyPositions: number[];
}

export interface ModMorphConfig {
  normal: ConfigBinding;
  morph: ConfigBinding;
  mods: number;
  keepMods: number;
}

export type MacroStepType =
  | "MACRO_STEP_BEHAVIOR"
  | "MACRO_STEP_TAP"
  | "MACRO_STEP_PRESS"
  | "MACRO_STEP_RELEASE"
  | "MACRO_STEP_TAP_TIME"
  | "MACRO_STEP_WAIT_TIME"
  | "MACRO_STEP_PAUSE_FOR_RELEASE"
  | "MACRO_STEP_PARAM_1TO1"
  | "MACRO_STEP_PARAM_1TO2"
  | "MACRO_STEP_PARAM_2TO1"
  | "MACRO_STEP_PARAM_2TO2";

export interface MacroStep {
  type: MacroStepType;
  /** The behavior for MACRO_STEP_BEHAVIOR, the time in param1 for the time steps. */
  binding: ConfigBinding;
}

export interface MacroConfig {
  waitMs: number;
  tapMs: number;
  /** 0, 1 or 2 parameters taken from the key: fixed by the firmware. */
  params: number;
  steps: MacroStep[];
}

export interface TapDanceConfig {
  tappingTermMs: number;
  bindings: ConfigBinding[];
}

export interface StickyKeyConfig {
  releaseAfterMs: number;
  quickRelease: boolean;
  lazy: boolean;
  ignoreModifiers: boolean;
  behaviorId: number;
}

export interface CapsWordConfig {
  mods: number;
  /** Keycodes as &kp writes them. */
  continueList: number[];
}

export interface KeyRepeatConfig {
  usagePages: number[];
}

export interface BehaviorConfig {
  name: string;
  inUse: boolean;
  holdTap?: HoldTapConfig;
  modMorph?: ModMorphConfig;
  macro?: MacroConfig;
  tapDance?: TapDanceConfig;
  stickyKey?: StickyKeyConfig;
  capsWord?: CapsWordConfig;
  keyRepeat?: KeyRepeatConfig;
}

export interface BehaviorsRequest {
  listAllBehaviors?: boolean;
  getBehaviorDetails?: { behaviorId: number };
  getConfig?: { behaviorId: number; defaults?: boolean };
  setConfig?: { behaviorId: number; config: BehaviorConfig };
}

export interface BehaviorsResponse {
  listAllBehaviors?: { behaviors: number[] };
  getBehaviorDetails?: BehaviorDetails;
  getConfig?: BehaviorConfig;
  /** "SET_BEHAVIOR_CONFIG_OK" or an error name. */
  setConfig?: string;
}

// live.proto

export interface LiveNotification {
  position?: { position: number; pressed: boolean };
  activeLayers?: number;
  keycode?: { usagePage: number; keycode: number; pressed: boolean; implicitModifiers: number };
  battery?: { right: boolean; percent: number; millivolts?: number };
}

export interface KeymapRequest {
  getKeymap?: boolean;
  getPhysicalLayouts?: boolean;
  setLayerBinding?: { layerId: number; keyPosition: number; binding: Binding };
  setSensorBinding?: { layerId: number; sensorIndex: number; binding: Binding };
  checkUnsavedChanges?: boolean;
  saveChanges?: boolean;
  discardChanges?: boolean;
  moveLayer?: { startIndex: number; destIndex: number };
  addLayer?: object;
  removeLayer?: { layerIndex: number };
  restoreLayer?: { layerId: number; atIndex: number };
  setLayerProps?: { layerId: number; name: string };
}

/** "..._OK" when it worked, another enum name otherwise. */
type Result<T> = { ok?: T; err?: string };

export interface KeymapResponse {
  getKeymap?: Keymap;
  getPhysicalLayouts?: PhysicalLayouts;
  setLayerBinding?: string;
  setSensorBinding?: string;
  checkUnsavedChanges?: boolean;
  saveChanges?: Result<boolean>;
  discardChanges?: boolean;
  moveLayer?: Result<Keymap>;
  addLayer?: Result<{ index: number; layer: Layer }>;
  removeLayer?: Result<object>;
  restoreLayer?: Result<Layer>;
  setLayerProps?: string;
}

// ---- Combos and conditional layers (zmk/combos.proto) ----

/** zmk.combos.Combo. An empty keyPositions list means no combo in that slot. */
export interface Combo {
  slot: number;
  name: string;
  keyPositions: number[];
  binding: Binding;
  timeoutMs: number;
  /** -1: off. */
  requirePriorIdleMs: number;
  /** Bitmask of layer ids; 0: all layers. */
  layers: number;
  slowRelease: boolean;
}

/** zmk.combos.ConditionalLayer ("layer rule"): turn on thenLayer while all ifLayers are on. */
export interface ConditionalLayer {
  /** Bitmask of layer ids. */
  ifLayers: number;
  thenLayer: number;
}

export interface CombosInfo {
  maxCombos: number;
  maxKeysPerCombo: number;
  maxConditionalLayers: number;
  comboSlots: number[];
  conditionalLayers: ConditionalLayer[];
}

export type CombosResult = "SET_OK" | "SET_ERR_GENERIC" | "SET_ERR_INVALID" | "SET_ERR_UNKNOWN_BEHAVIOR" | "SET_ERR_NO_SLOT";

export interface CombosRequest {
  getInfo?: boolean;
  getCombo?: number;
  setCombo?: Combo;
  removeCombo?: number;
  setConditionalLayers?: { conditionalLayers: ConditionalLayer[] };
}

export interface CombosResponse {
  getInfo?: CombosInfo;
  getCombo?: Combo;
  setCombo?: CombosResult;
  removeCombo?: CombosResult;
  setConditionalLayers?: CombosResult;
}

// ---- Device settings (zmk/settings.proto) ----

/** zmk.settings.Settings: the runtime .conf options, the same on both halves. */
export interface Settings {
  /** 0: never. */
  idleSeconds: number;
  /** 0: never. */
  sleepMinutes: number;
  debouncePressMs: number;
  debounceReleaseMs: number;
  batteryIntervalSeconds: number;
  /** 0: no battery bar. */
  batteryBarMs: number;
  underglowOffIdle: boolean;
  /** Off without USB power. */
  underglowOffBattery: boolean;
  underglowBrightnessMin: number;
  underglowBrightnessMax: number;
  underglowHueStep: number;
  underglowSaturationStep: number;
  underglowBrightnessStep: number;
  backlightOffIdle: boolean;
  backlightOffBattery: boolean;
  backlightBrightnessStep: number;
}

export interface Underglow {
  on: boolean;
  /** 0 solid, 1 breathe, 2 spectrum, 3 swirl. */
  effect: number;
  hue: number;
  saturation: number;
  brightness: number;
  /** 1 .. 5. */
  speed: number;
}

export interface Backlight {
  on: boolean;
  brightness: number;
}

export interface SettingsFeatures {
  sleep: boolean;
  underglow: boolean;
  backlight: boolean;
  battery: boolean;
  split: boolean;
  underglowEffects: number;
}

export interface GetSettingsResponse {
  current: Settings;
  defaults: Settings;
  /** Absent: right half not connected, or firmware without settings. */
  right?: Settings;
  underglow?: Underglow;
  backlight?: Backlight;
  features: SettingsFeatures;
}

/** zmk.settings.Output (the device subsystem has its own Output with OUTPUT_NONE). */
export type SettingsOutput = "OUTPUT_USB" | "OUTPUT_BLE";

export interface Profile {
  index: number;
  name: string;
  paired: boolean;
  connected: boolean;
  address: string;
}

export interface ProfilesResponse {
  profiles: Profile[];
  active: number;
  output: SettingsOutput;
  usbReady: boolean;
}

export type SettingsResult = "SET_OK" | "SET_ERR_GENERIC" | "SET_ERR_INVALID" | "SET_ERR_NOT_SUPPORTED";

export interface SettingsRequest {
  getSettings?: boolean;
  setSettings?: Settings;
  setUnderglow?: Underglow;
  setBacklight?: Backlight;
  getProfiles?: boolean;
  selectProfile?: number;
  clearProfile?: number;
  renameProfile?: { index: number; name: string };
  selectOutput?: SettingsOutput;
}

export interface SettingsResponse {
  getSettings?: GetSettingsResponse;
  setSettings?: SettingsResult;
  setUnderglow?: SettingsResult;
  setBacklight?: SettingsResult;
  getProfiles?: ProfilesResponse;
  selectProfile?: SettingsResult;
  clearProfile?: SettingsResult;
  renameProfile?: SettingsResult;
  selectOutput?: SettingsResult;
}

/** zmk.studio.Request without request_id (the host assigns it). */
export interface Request {
  core?: { resetSettings?: boolean };
  device?: { getInfo?: boolean; getStatus?: boolean };
  keymap?: KeymapRequest;
  behaviors?: BehaviorsRequest;
  live?: { subscribe?: boolean };
  combos?: CombosRequest;
  settings?: SettingsRequest;
}

/** zmk.studio.RequestResponse. */
export interface RequestResponse {
  requestId: number;
  core?: { resetSettings?: boolean };
  device?: { getInfo?: DeviceInfo; getStatus?: DeviceStatus };
  keymap?: KeymapResponse;
  behaviors?: BehaviorsResponse;
  live?: { subscribe?: { activeLayers: number } };
  combos?: CombosResponse;
  settings?: SettingsResponse;
}

/** zmk.studio.Notification. */
export interface Notification {
  live?: LiveNotification;
  keymap?: { unsavedChangesStatusChanged?: boolean };
}

/** The keymap file in the repo, as the host reads it for Export. */
export interface KeymapFile {
  path: string;
  text: string;
}

export type ConnectionPreference = "auto" | "usb" | "bluetooth";

// Host (C#) data: SofleManager.Core.WindowsKeyboardLayout.

export interface KeyCharacters {
  base: string;
  shift: string;
  altGr: string;
  shiftAltGr: string;
  /** Bit mask of dead levels: 1 base, 2 shift, 4 AltGr, 8 Shift+AltGr. */
  dead: number;
}

export interface KeyboardLayoutInfo {
  id: string;
  name: string;
  hasAltGr: boolean;
  /** By HID keyboard usage (page 7), as a JSON object with numeric string keys. */
  keys: Record<string, KeyCharacters>;
}

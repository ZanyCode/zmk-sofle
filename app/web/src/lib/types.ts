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
}

// live.proto

export interface LiveNotification {
  position?: { position: number; pressed: boolean };
  activeLayers?: number;
  keycode?: { usagePage: number; keycode: number; pressed: boolean; implicitModifiers: number };
  battery?: { right: boolean; percent: number };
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

/** zmk.studio.Request without request_id (the host assigns it). */
export interface Request {
  core?: { resetSettings?: boolean };
  device?: { getInfo?: boolean; getStatus?: boolean };
  keymap?: KeymapRequest;
  behaviors?: { listAllBehaviors?: boolean; getBehaviorDetails?: { behaviorId: number } };
  live?: { subscribe?: boolean };
}

/** zmk.studio.RequestResponse. */
export interface RequestResponse {
  requestId: number;
  core?: { resetSettings?: boolean };
  device?: { getInfo?: DeviceInfo; getStatus?: DeviceStatus };
  keymap?: KeymapResponse;
  behaviors?: { listAllBehaviors?: { behaviors: number[] }; getBehaviorDetails?: BehaviorDetails };
  live?: { subscribe?: { activeLayers: number } };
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

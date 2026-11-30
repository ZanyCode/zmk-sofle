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

/** zmk.studio.Request without request_id (the host assigns it). */
export interface Request {
  device?: { getInfo?: boolean; getStatus?: boolean };
}

/** zmk.studio.RequestResponse. */
export interface RequestResponse {
  requestId: number;
  device?: { getInfo?: DeviceInfo; getStatus?: DeviceStatus };
}

export type ConnectionPreference = "auto" | "usb" | "bluetooth";

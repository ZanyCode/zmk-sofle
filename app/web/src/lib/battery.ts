// Battery voltage is the number the app shows; the firmware's percentage (an estimate from a
// LiPo's resting-voltage curve) fills the rings and bars.

/** "3.92 V"; "–" while unknown (0 or missing). */
export function volts(millivolts: number | null | undefined): string {
  return millivolts ? `${(millivolts / 1000).toFixed(2)} V` : "–";
}

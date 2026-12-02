// Battery voltage is what the app shows: the firmware's percentage is a straight line from
// 3.45 V to 4.20 V and does not follow a LiPo's discharge curve. The percentage only fills the
// rings and bars.

/** "3.92 V"; "–" while unknown (0 or missing). */
export function volts(millivolts: number | null | undefined): string {
  return millivolts ? `${(millivolts / 1000).toFixed(2)} V` : "–";
}

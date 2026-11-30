// Facts about this Eyelash Sofle the keyboard does not report. The firmware's layout includes a
// 5-way switch (positions 6, 19, 32, 45, 58) and a knob press (52) in the middle, but this
// keyboard has neither, so those positions are not drawn.

export const ABSENT_KEYS = new Set([6, 19, 32, 45, 52, 58]);

export function whereIs(position: number): string {
  const right = position < 52 ? position % 13 > 6 : position >= 59;
  const row = position < 52 ? Math.floor(position / 13) + 1 : 5;
  return `${right ? "Right" : "Left"} half · row ${row} · position ${position}`;
}

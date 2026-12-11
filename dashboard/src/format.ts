// Display helpers shared by the components. The board sends SI units; the
// conversion to what a New York audience reads happens here, in one place.

export const cToF = (c: number) => (c * 9) / 5 + 32;

// The station is in New York, so every time on the page is New York time,
// whatever time zone the viewing laptop is set to.
export const TIME_ZONE = "America/New_York";

const TIME = new Intl.DateTimeFormat("en-US", { timeZone: TIME_ZONE, hour: "numeric", minute: "2-digit" });

export const formatTime = (d: Date) => TIME.format(d);

const HOUR = new Intl.DateTimeFormat("en-US", { timeZone: TIME_ZONE, hour: "numeric" });

// "4 PM": for the hour ticks on a chart's time axis.
export const formatHour = (d: Date) => HOUR.format(d);

// "6 h" or "45 min": how much history a trend actually covers.
export function formatSpan(ms: number): string {
  const minutes = Math.round(ms / 60_000);
  return minutes >= 60 ? `${Math.round(minutes / 60)} h` : `${minutes} min`;
}

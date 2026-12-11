import { useEffect, useState } from "react";
import { TIME_ZONE } from "../format";
import { getSunTimes } from "../sunTimes";

// Board is deployed in Manhattan; any point in it gives sunrise/sunset times
// within a minute or two of each other, so this doesn't need to be exact.
const LAT = 40.7831;
const LON = -73.9712;

// timeZoneName: "short" gives "EST" or "EDT" correctly depending on the date,
// rather than hardcoding one — Eastern Time isn't EST for half the year.
const FORMAT = new Intl.DateTimeFormat("en-US", {
  timeZone: TIME_ZONE,
  hour: "2-digit",
  minute: "2-digit",
  hour12: true,
  timeZoneName: "short",
});

// "THU DEC 10", for the small line under the time.
const DATE = new Intl.DateTimeFormat("en-US", {
  timeZone: TIME_ZONE,
  weekday: "short",
  month: "short",
  day: "numeric",
});

function part(parts: Intl.DateTimeFormatPart[], type: Intl.DateTimeFormatPartTypes): string {
  return parts.find((p) => p.type === type)?.value ?? "";
}

// Windows around the real sunrise/sunset moments (computed for Manhattan,
// for *this* date — so they correctly shift through the year and across
// DST) rather than fixed clock hours.
const TWILIGHT_WINDOW_MS = 30 * 60 * 1000;

function iconFor(now: Date): { src: string; alt: string } {
  const { sunrise, sunset } = getSunTimes(now, LAT, LON);
  const t = now.getTime();
  if (Math.abs(t - sunrise.getTime()) <= TWILIGHT_WINDOW_MS) return { src: "/sunrise-svgrepo-com.svg", alt: "Sunrise" };
  if (Math.abs(t - sunset.getTime()) <= TWILIGHT_WINDOW_MS) return { src: "/sunset-svgrepo-com.svg", alt: "Sunset" };
  if (t > sunrise.getTime() && t < sunset.getTime()) return { src: "/sun-svgrepo-com.svg", alt: "Daytime" };
  return { src: "/moon-stars-svgrepo-com.svg", alt: "Night" };
}

export function DigitalClock() {
  const [now, setNow] = useState(() => new Date());

  useEffect(() => {
    // No seconds displayed, so no need to re-render every second.
    const id = setInterval(() => setNow(new Date()), 10_000);
    return () => clearInterval(id);
  }, []);

  const parts = FORMAT.formatToParts(now);
  const hour = part(parts, "hour");
  const minute = part(parts, "minute");
  const dayPeriod = part(parts, "dayPeriod");
  const zone = part(parts, "timeZoneName");
  const icon = iconFor(now);

  return (
    <div className="digital-clock-row">
      <div className="digital-clock" aria-label={`Current time, ${zone}`}>
        <span className="digital-clock-time">
          {hour}:{minute}
        </span>
        <span className="digital-clock-meta">
          {dayPeriod} {zone} · {DATE.format(now).replace(",", "").toUpperCase()}
        </span>
      </div>
      <div className="digital-clock-icon-wrap">
        <img src={icon.src} alt={icon.alt} className="digital-clock-icon" />
      </div>
    </div>
  );
}

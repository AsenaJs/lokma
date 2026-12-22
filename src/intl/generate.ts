/**
 * Writes the tables of `data/` from what the stock `bun` of the machine says. Run it with `bun src/intl/generate.ts`.
 * It needs `zdump` and the zone files of the system. `README.md` has the formats.
 */
import { execFileSync } from "node:child_process";
import { readdirSync, statSync } from "node:fs";
import { join } from "node:path";

const data = join(import.meta.dir, "data");

function write(name: string, lines: string[]) {
  const text = Buffer.from(lines.join("\n") + "\n");
  const frame = Bun.zstdCompressSync(text, { level: 22 });
  Bun.write(join(data, name), frame);
  console.log(name, "lines", lines.length, "bytes", text.length, "packed", frame.length);
}

const probe = new Date(Date.UTC(2024, 0, 5, 3, 4, 9, 7));

function letters(type: string, value: string, flexible: boolean): string {
  const number = (letter: string) => `{${value.length === 2 && value.startsWith("0") ? letter + letter : letter}}`;
  switch (type) {
    case "literal":
      if (/[{}\n]/.test(value)) throw new Error("a literal that the format cannot carry: " + value);
      return value;
    case "era":
      return { AD: "{G}", "Anno Domini": "{GGGG}", A: "{GGGGG}" }[value]!;
    case "year":
      return value === "2024" ? "{y}" : "{yy}";
    case "month":
      return { "1": "{M}", "01": "{MM}", Jan: "{MMM}", January: "{MMMM}", J: "{MMMMM}" }[value]!;
    case "day":
      return number("d");
    case "weekday":
      return { Fri: "{E}", Friday: "{EEEE}", F: "{EEEEE}" }[value]!;
    case "dayPeriod":
      return flexible ? "{B}" : "{a}";
    case "hour":
      return number("h");
    case "minute":
      return number("m");
    case "second":
      return number("s");
    case "fractionalSecond":
      return "{S}";
  }
  throw new Error("a part of an unknown type: " + type);
}

function pattern(options: Intl.DateTimeFormatOptions): string {
  const parts = new Intl.DateTimeFormat("en-US", { timeZone: "UTC", ...options }).formatToParts(probe);
  return parts.map(part => letters(part.type, part.value, options.dayPeriod !== undefined)).join("");
}

function datePatterns(): string[] {
  const texts = [undefined, "narrow", "short", "long"] as const;
  const numbers = [undefined, "numeric", "2-digit"] as const;
  const months = [undefined, "numeric", "2-digit", "narrow", "short", "long"] as const;
  const lines: string[] = [];
  for (const era of texts)
    for (const weekday of texts)
      for (const year of numbers)
        for (const month of months)
          for (const day of numbers) {
            const empty = !era && !weekday && !year && !month && !day;
            lines.push(empty ? "" : pattern({ era, weekday, year, month, day }));
          }
  return lines;
}

function timePatterns(): string[] {
  const numbers = [undefined, "numeric", "2-digit"] as const;
  const lines: string[] = [];
  for (const hourCycle of ["h12", "h23"] as const)
    for (const hour of numbers)
      for (const minute of numbers)
        for (const second of numbers)
          for (const dayPeriod of [undefined, "short"] as const)
            for (const fractionalSecondDigits of [undefined, 1] as const) {
              const empty = !hour && !minute && !second && !dayPeriod && !fractionalSecondDigits;
              let line = empty
                ? ""
                : pattern({ hourCycle, hour, minute, second, dayPeriod, fractionalSecondDigits });
              if (hourCycle === "h23") line = line.replaceAll("{hh}", "{HH}").replaceAll("{h}", "{H}");
              lines.push(line);
            }
  return lines;
}

function zoneNames(folder: string, prefix = ""): string[] {
  const skipped = /^(posix|right|posixrules|localtime|Factory)$|\.(tab|zi|list)$|^(leapseconds|leap-seconds|SECURITY|[a-z])/;
  return readdirSync(folder)
    .flatMap(entry => {
      if (!prefix && skipped.test(entry)) return [];
      const path = join(folder, entry);
      return statSync(path).isDirectory() ? zoneNames(path, prefix + entry + "/") : [prefix + entry];
    });
}

/** The instants at which the system's zone changes, with the flag for summer time that holds from then on. */
function changes(zone: string): { time: number; flag: number }[] {
  const dump = execFileSync("zdump", ["-v", "-c", "1900,2038", zone]).toString();
  const found: { time: number; flag: number }[] = [];
  for (const line of dump.split("\n")) {
    const match = line.match(/^\S+\s+(.+?) UT = .*isdst=([01]) gmtoff=/);
    if (!match) continue;
    const time = Date.parse(match[1] + " UTC");
    if (Number.isFinite(time)) found.push({ time, flag: Number(match[2]) });
  }
  return found;
}

const offsetName = /^GMT([+-]\d{1,2}(:\d\d){0,2})?$/;

function zoneLine(zone: string): string {
  const instants = changes(zone);
  if (!instants.some(instant => instant.flag === 0)) instants.push({ time: Date.UTC(2024, 0, 15), flag: 0 });
  process.env.TZ = zone;
  const columns: string[] = [zone];
  const part = (timeZoneName: "short" | "long", time: number) =>
    new Intl.DateTimeFormat("en-US", { timeZone: zone, hour: "numeric", timeZoneName })
      .formatToParts(time)
      .find(found => found.type === "timeZoneName")!.value;
  const of = [0, 1].map(flag => {
    const all = instants.filter(instant => instant.flag === flag).map(instant => instant.time);
    const modern = all.filter(time => time >= Date.UTC(1971, 0, 1));
    const times = modern.length ? modern : all;
    if (!times.length) return undefined;
    const counts = new Map<string, number>();
    for (const time of times) {
      const text = new Date(time).toString();
      const name = text.slice(text.indexOf("(") + 1, -1);
      counts.set(name, (counts.get(name) ?? 0) + 1);
    }
    const name = [...counts].sort((a, b) => b[1] - a[1])[0][0];
    const recent = modern.filter(time => time >= Date.UTC(2020, 0, 1) && time < Date.UTC(2026, 0, 1));
    const now = [Date.UTC(2025, 0, 15), Date.UTC(2025, 6, 15)];
    const at = recent
      .slice(-2)
      .concat(flag === 0 ? now : [])
      .find(time => {
        const text = new Date(time).toString();
        return text.slice(text.indexOf("(") + 1, -1) === name;
      });
    const long = at === undefined ? name : part("long", at);
    const short = part("short", at ?? times.at(-1)!);
    return [name, long, short].map(value => (offsetName.test(value) && value !== "GMT" ? "" : value));
  });
  const standard = of[0]!;
  const summer = of[1] ?? standard;
  return columns.concat(standard[0], summer[0], standard[1], summer[1], standard[2], summer[2]).join(";");
}

function currencies(): string[] {
  const format = (currency: string, options: Intl.NumberFormatOptions, value: number) =>
    new Intl.NumberFormat("en-US", {
      style: "currency",
      currency,
      minimumFractionDigits: 0,
      maximumFractionDigits: 0,
      ...options,
    }).format(value);
  const symbol = (text: string) => text.replace(/1$/, "").replace(/\u00a0$/, "");
  return Intl.supportedValuesOf("currency").map(code => {
    const digits = new Intl.NumberFormat("en-US", { style: "currency", currency: code }).resolvedOptions()
      .minimumFractionDigits;
    const wide = symbol(format(code, {}, 1));
    const narrow = symbol(format(code, { currencyDisplay: "narrowSymbol" }, 1));
    const one = format(code, { currencyDisplay: "name" }, 1).replace(/^1 /, "");
    const other = format(code, { currencyDisplay: "name" }, 2).replace(/^2 /, "");
    return [code, digits === 2 ? "" : digits, wide === code ? "" : wide, narrow === wide ? "" : narrow, one, other].join(
      ";",
    );
  });
}

write("en-dates.zst", datePatterns().concat(timePatterns()));
write("en-currencies.zst", currencies());
const lower = (zone: string) => zone.toLowerCase();
const zones = zoneNames("/usr/share/zoneinfo").sort((a, b) => (lower(a) < lower(b) ? -1 : 1));
write("zones.zst", zones.map(zoneLine));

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

/** `Intl.DateTimeFormat` adds a date to an era that comes alone, `toLocaleTimeString` does not. */
const eraAlone = { narrow: "{GGGGG}", short: "{G}", long: "{GGGG}" };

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
            const alone = era && !weekday && !year && !month && !day;
            lines.push(empty ? "" : alone ? eraAlone[era] : pattern({ era, weekday, year, month, day }));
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
            for (const fractionalSecondDigits of [undefined, 1, 2, 3] as const) {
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

type Sample = { time: number; flag: number; offset: number; name: string };

/** The instants at which the system's zone changes, with what holds from then on, and two of today. */
function samples(zone: string): Sample[] {
  const dump = execFileSync("zdump", ["-v", "-c", "1900,2038", zone]).toString();
  const changes: Omit<Sample, "name">[] = [];
  for (const line of dump.split("\n")) {
    const match = line.match(/^\S+\s+(.+?) UT = .*isdst=([01]) gmtoff=(-?\d+)/);
    if (!match) continue;
    const time = Date.parse(match[1] + " UTC");
    if (Number.isFinite(time)) changes.push({ time, flag: Number(match[2]), offset: Number(match[3]) });
  }
  for (const time of [Date.UTC(2025, 0, 15), Date.UTC(2025, 6, 15)]) {
    const holding = changes.findLast(change => change.time <= time);
    const offset = Math.round(-new Date(time).getTimezoneOffset() * 60);
    changes.push({ time, flag: holding?.flag ?? 0, offset: holding?.offset ?? offset });
  }
  return changes.map(change => ({ ...change, name: dateStringName(change.time) }));
}

function dateStringName(time: number): string {
  const text = new Date(time).toString();
  return text.slice(text.indexOf("(") + 1, -1);
}

const offsetName = /^GMT([+-]\d{1,2}(:\d\d){0,2})?$/;

/** The name that most of the samples have, of the newest ones that there are. */
function usualName(of: Sample[]): string | undefined {
  const recent = of.filter(sample => sample.time >= Date.UTC(2020, 0, 1));
  const modern = of.filter(sample => sample.time >= Date.UTC(1971, 0, 1));
  const counted = recent.length ? recent : modern.length ? modern : of;
  const counts = new Map<string, number>();
  for (const { name } of counted) counts.set(name, (counts.get(name) ?? 0) + 1);
  return [...counts].sort((a, b) => b[1] - a[1])[0]?.[0];
}

/** How many of the samples since 1971 the two names get wrong. */
function mistakes(all: Sample[], isSummer: (sample: Sample) => boolean): number {
  const names = [false, true].map(summer => usualName(all.filter(sample => isSummer(sample) === summer)));
  return all.filter(
    sample => sample.time >= Date.UTC(1971, 0, 1) && sample.name !== (names[Number(isSummer(sample))] ?? names[0]),
  ).length;
}

/**
 * The line of a zone in the table. Some zone files call the winter "summer time", with a negative saving. Where the
 * offset tells the two names apart better than the flag does, the line carries the offset of summer time.
 */
function zoneLine(zone: string): string {
  process.env.TZ = zone;
  const all = samples(zone);
  const part = (timeZoneName: "short" | "long", time: number) =>
    new Intl.DateTimeFormat("en-US", { timeZone: zone, hour: "numeric", timeZoneName })
      .formatToParts(time)
      .find(found => found.type === "timeZoneName")!.value;

  let isSummer = (sample: Sample) => sample.flag === 1;
  let summerOffset = "";
  let fewest = mistakes(all, isSummer);
  const offsets = new Set(all.filter(sample => sample.time >= Date.UTC(1971, 0, 1)).map(sample => sample.offset));
  for (const offset of [...offsets].sort((a, b) => b - a)) {
    const byOffset = (sample: Sample) => sample.offset === offset;
    const found = mistakes(all, byOffset);
    if (found < fewest) [isSummer, summerOffset, fewest] = [byOffset, String(offset), found];
  }

  const of = [false, true].map(summer => {
    const these = all.filter(sample => isSummer(sample) === summer);
    const name = usualName(these);
    if (name === undefined) return undefined;
    const named = these.filter(sample => sample.name === name);
    const at = named.findLast(sample => sample.time >= Date.UTC(2020, 0, 1) && sample.time < Date.UTC(2026, 0, 1));
    const long = at ? part("long", at.time) : name;
    const short = part("short", (at ?? named.at(-1)!).time);
    return [name, ...[long, short].map(value => (offsetName.test(value) && value !== "GMT" ? "" : value))];
  });
  const standard = of[0] ?? of[1]!;
  const summer = of[1] ?? standard;
  const columns = [zone, standard[0], summer[0], standard[1], summer[1], standard[2], summer[2]];
  if (summerOffset) columns.push(summerOffset);
  return columns.join(";");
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
write("zone-list.zst", Intl.supportedValuesOf("timeZone"));
write("zones.zst", zones.map(zoneLine));

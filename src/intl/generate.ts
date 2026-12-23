/**
 * Writes the tables of `data/` from what the stock `bun` of the machine says. Run it with `bun src/intl/generate.ts`.
 * A language is an entry of `languages` here, of `LANGUAGES` in `tables.rs` and of `intl_options_languages`.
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

/** What cannot be asked of the stock `bun`: the plural rules of CLDR and the letters that a language orders on their own. */
type Language = {
  code: string;
  tag: string;
  plural: { cardinal: [string, string][]; ordinal: [string, string][] };
  /** A letter, and the letters of the root order that it sorts like, followed by `\uffff` if it comes after all of them. */
  collation: [string, string][];
};

const after = "\uffff";

const languages: Language[] = [
  {
    code: "en",
    tag: "en-US",
    plural: {
      cardinal: [
        ["one", "^0*1(E0)?$"],
        ["other", ""],
      ],
      ordinal: [
        ["one", "^(1|\\d*[02-9]1)([.]0+)?$"],
        ["two", "^(2|\\d*[02-9]2)([.]0+)?$"],
        ["few", "^(3|\\d*[02-9]3)([.]0+)?$"],
        ["other", ""],
      ],
    },
    collation: [],
  },
  {
    code: "tr",
    tag: "tr-TR",
    plural: {
      cardinal: [
        ["one", "^0*1([.]0+)?(E0)?$"],
        ["other", ""],
      ],
      ordinal: [["other", ""]],
    },
    collation: [
      ["ç", "c" + after],
      ["Ç", "C" + after],
      ["ğ", "g" + after],
      ["Ğ", "G" + after],
      ["ı", "h" + after],
      ["I", "H" + after],
      ["İ", "I"],
      ["ö", "o" + after],
      ["Ö", "O" + after],
      ["ş", "s" + after],
      ["Ş", "S" + after],
      ["ü", "u" + after],
      ["Ü", "U" + after],
    ],
  },
];

type Names = { months: Record<string, string[]>; weekdays: Record<string, string[]>; eras: Record<string, string[]> };

const widths = ["long", "short", "narrow"] as const;

function partOf(tag: string, options: Intl.DateTimeFormatOptions, type: string, time: number): string {
  const parts = new Intl.DateTimeFormat(tag, { timeZone: "UTC", ...options }).formatToParts(time);
  return parts.find(part => part.type === type)!.value;
}

function calendarNames(tag: string): Names {
  const months: Names["months"] = {};
  const weekdays: Names["weekdays"] = {};
  const eras: Names["eras"] = {};
  for (const width of widths) {
    months[width] = Array.from({ length: 12 }, (_, month) =>
      partOf(tag, { month: width }, "month", Date.UTC(2024, month, 5)),
    );
    weekdays[width] = Array.from({ length: 7 }, (_, day) =>
      partOf(tag, { weekday: width }, "weekday", Date.UTC(2024, 0, 7 + day)),
    );
    eras[width] = [-1, 2024].map(year => {
      const time = new Date(Date.UTC(2024, 0, 5)).setUTCFullYear(year);
      return partOf(tag, { era: width, year: "numeric", month: "numeric", day: "numeric" }, "era", time);
    });
  }
  return { months, weekdays, eras };
}

function letters(type: string, value: string, asked: Intl.DateTimeFormatOptions, names: Names): string {
  const number = (letter: string) => `{${value.length === 2 && value.startsWith("0") ? letter + letter : letter}}`;
  switch (type) {
    case "literal":
      if (/[{}\n]/.test(value)) throw new Error("a literal that the format cannot carry: " + value);
      return value;
    case "era":
      if (value === names.eras.long[1]) return "{GGGG}";
      return value === names.eras.short[1] && asked.era !== "narrow" ? "{G}" : "{GGGGG}";
    case "year":
      return value === "2024" ? "{y}" : "{yy}";
    case "month":
      if (value === "1") return "{M}";
      if (value === "01") return "{MM}";
      if (value === names.months.long[0]) return "{MMMM}";
      return value === names.months.short[0] ? "{MMM}" : "{MMMMM}";
    case "day":
      return number("d");
    case "weekday":
      if (value === names.weekdays.long[5]) return "{EEEE}";
      return value === names.weekdays.short[5] ? "{E}" : "{EEEEE}";
    case "dayPeriod":
      return asked.dayPeriod ? "{B}" : "{a}";
    case "hour":
      return number("h");
    case "minute":
      return number("m");
    case "second":
      return number("s");
    case "fractionalSecond":
      return "{S}";
    case "timeZoneName":
      return value.length > 3 ? "{zzzz}" : "{z}";
  }
  throw new Error("a part of an unknown type: " + type);
}

function pattern(tag: string, names: Names, options: Intl.DateTimeFormatOptions): string {
  const parts = new Intl.DateTimeFormat(tag, { timeZone: "UTC", ...options }).formatToParts(probe);
  return parts.map(part => letters(part.type, part.value, options, names)).join("");
}

/** `Intl.DateTimeFormat` adds a date to an era that comes alone, `toLocaleTimeString` does not. */
const eraAlone = { narrow: "{GGGGG}", short: "{G}", long: "{GGGG}" };

function datePatterns(tag: string, names: Names): string[] {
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
            lines.push(empty ? "" : alone ? eraAlone[era] : pattern(tag, names, { era, weekday, year, month, day }));
          }
  return lines;
}

function timePatterns(tag: string, names: Names): string[] {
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
                : pattern(tag, names, { hourCycle, hour, minute, second, dayPeriod, fractionalSecondDigits });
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
function zoneLine(zone: string, others: Map<string, string[]>): string {
  process.env.TZ = zone;
  const all = samples(zone);
  const part = (timeZoneName: "short" | "long", time: number, tag = "en-US") =>
    new Intl.DateTimeFormat(tag, { timeZone: zone, hour: "numeric", timeZoneName })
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

  const times: (number | undefined)[] = [];
  const of = [false, true].map(summer => {
    const these = all.filter(sample => isSummer(sample) === summer);
    const name = usualName(these);
    if (name === undefined) return undefined;
    const named = these.filter(sample => sample.name === name);
    const at = named.findLast(sample => sample.time >= Date.UTC(2020, 0, 1) && sample.time < Date.UTC(2026, 0, 1));
    const long = at ? part("long", at.time) : name;
    const short = part("short", (at ?? named.at(-1)!).time);
    times[Number(summer)] = (at ?? named.at(-1)!).time;
    return [name, ...[long, short].map(value => (offsetName.test(value) && value !== "GMT" ? "" : value))];
  });
  const held = [times[0] ?? times[1]!, times[1] ?? times[0]!];
  for (const [tag, lines] of others) {
    const named = (width: "long" | "short") =>
      held.map(time => part(width, time, tag)).map(value => (offsetName.test(value) && value !== "GMT" ? "" : value));
    lines.push([...named("long"), ...named("short")].join(";"));
  }
  const standard = of[0] ?? of[1]!;
  const summer = of[1] ?? standard;
  const columns = [zone, standard[0], summer[0], standard[1], summer[1], standard[2], summer[2]];
  if (summerOffset) columns.push(summerOffset);
  return columns.join(";");
}

function currencies(tag: string): string[] {
  const format = (currency: string, options: Intl.NumberFormatOptions, value: number) =>
    new Intl.NumberFormat(tag, {
      style: "currency",
      currency,
      minimumFractionDigits: 0,
      maximumFractionDigits: 0,
      ...options,
    }).format(value);
  const symbol = (text: string) => text.replace(/1$/, "").replace(/\u00a0$/, "");
  return Intl.supportedValuesOf("currency").map(code => {
    const digits = new Intl.NumberFormat(tag, { style: "currency", currency: code }).resolvedOptions()
      .minimumFractionDigits;
    const isPlain =
      format(code, { currencySign: "accounting" }, -1) === format(code, {}, -1) &&
      format("USD", { currencySign: "accounting" }, -1) !== format("USD", {}, -1);
    const wide = symbol(format(code, {}, 1));
    const narrow = symbol(format(code, { currencyDisplay: "narrowSymbol" }, 1));
    const one = format(code, { currencyDisplay: "name" }, 1).replace(/^1 /, "");
    const other = format(code, { currencyDisplay: "name" }, 2).replace(/^2 /, "");
    const line = [code, digits === 2 ? "" : digits, wide === code ? "" : wide, narrow === wide ? "" : narrow, one, other];
    if (isPlain) line.push("plain");
    return line.join(";");
  });
}

/** `type;code`, a tab, the name. A key with `short/` or `narrow/` before it is one whose name differs in that style. */
function displayNames(tag: string): string[] {
  type Type = Intl.DisplayNamesOptions["type"];
  const names = new Map<string, string>();
  const of = (type: Type, style: Intl.DisplayNamesOptions["style"], languageDisplay: "dialect" | "standard" = "dialect") =>
    new Intl.DisplayNames(tag, { type, style, fallback: "none", languageDisplay } as Intl.DisplayNamesOptions);
  const letters = [..."ABCDEFGHIJKLMNOPQRSTUVWXYZ"];
  const combinations = (count: number): string[] =>
    count ? combinations(count - 1).flatMap(start => letters.map(letter => start + letter)) : [""];
  const lower = (codes: string[]) => codes.map(code => code.toLowerCase());
  const title = (codes: string[]) => codes.map(code => code[0] + code.slice(1).toLowerCase());
  const regions = combinations(2).concat(Array.from({ length: 1000 }, (_, i) => String(i).padStart(3, "0")));
  const codes: [Type, string[]][] = [
    ["language", lower(combinations(2).concat(combinations(3)))],
    ["region", regions],
    ["script", title(combinations(4))],
    ["currency", Intl.supportedValuesOf("currency")],
    ["calendar", [...Intl.supportedValuesOf("calendar"), "gregorian", "islamicc", "islamic"]],
    [
      "dateTimeField" as Type,
      "era year quarter month weekOfYear weekday day dayPeriod hour minute second timeZoneName".split(" "),
    ],
  ];
  const found = new Map<Type, string[]>();
  for (const [type, all] of codes) {
    const long = of(type, "long");
    const others = (["short", "narrow"] as const).map(style => [style, of(type, style)] as const);
    for (const code of all) {
      let name: string | undefined;
      try {
        name = long.of(code);
      } catch {
        continue;
      }
      if (name === undefined) continue;
      if (!found.has(type)) found.set(type, []);
      found.get(type)!.push(code);
      names.set(`${type};${code}`, name);
      for (const [style, formatter] of others) {
        const other = formatter.of(code);
        if (other !== undefined && other !== name) names.set(`${style}/${type};${code}`, other);
      }
    }
  }
  const dialect = of("language", "long");
  const standard = of("language", "long", "standard");
  const others = (["short", "narrow"] as const).map(style => [style, of("language", style)] as const);
  for (const language of found.get("language")!.filter(code => code.length === 2)) {
    const suffixes = found.get("region")!.concat(found.get("script")!, "Hans-CN", "Hant-TW", "Hant-HK");
    for (const suffix of suffixes) {
      const code = `${language}-${suffix}`;
      if (Intl.getCanonicalLocales(code)[0] !== code) continue;
      const name = dialect.of(code);
      if (name === undefined || name === standard.of(code)) continue;
      names.set(`language;${code}`, name);
      for (const [style, formatter] of others) {
        const other = formatter.of(code);
        if (other !== undefined && other !== name) names.set(`${style}/language;${code}`, other);
      }
    }
  }
  return [...names].sort(([a], [b]) => (a < b ? -1 : 1)).map(([key, name]) => `${key}\t${name}`);
}

type Part = { type: string; value: string };

/** A number pattern: `{s}` the sign, `{c}` the currency, `{p}` the sign of percent, `{n}` the number. */
function shape(tag: string, options: Intl.NumberFormatOptions, value: number): string {
  const parts: Part[] = new Intl.NumberFormat(tag, options).formatToParts(value);
  let text = "";
  for (let i = 0; i < parts.length; i++) {
    const { type, value } = parts[i];
    const next = parts[i + 1]?.type;
    if (type === "minusSign" || type === "plusSign") text += "{s}";
    else if (type === "currency") text += "{c}";
    else if (type === "percentSign" || type === "unit") text += "{p}";
    else if (type === "literal" && next !== "compact") text += value;
    else if (!text.endsWith("{n}")) text += "{n}";
  }
  return text;
}

function numberWords(tag: string): [string, string][] {
  const parts = (options: Intl.NumberFormatOptions, value: number): Part[] =>
    new Intl.NumberFormat(tag, options).formatToParts(value);
  const symbol = (type: string, options: Intl.NumberFormatOptions, value: number) =>
    parts(options, value).find(part => part.type === type)!.value;
  const usd = { style: "currency", currency: "USD" } as const;
  const percent = { style: "percent" } as const;
  const found: [string, string][] = [
    ["number/decimal", symbol("decimal", {}, 1.5)],
    ["number/group", symbol("group", {}, 10000)],
    ["number/nan", symbol("nan", {}, NaN)],
    ["number/infinity", symbol("infinity", {}, Infinity)],
    ["number/minus", symbol("minusSign", {}, -1)],
    ["number/plus", symbol("plusSign", { signDisplay: "always" }, 1)],
    ["number/percentSign", symbol("percentSign", percent, 1)],
    ["number/exponent", symbol("exponentSeparator", { notation: "scientific" }, 1)],
    ["number/percent", shape(tag, percent, -0.12)],
    ["number/compactPercent", shape(tag, { style: "percent", notation: "compact" }, -0.12)],
    ["number/currency", shape(tag, usd, -5)],
    ["number/accounting", shape(tag, { ...usd, currencySign: "accounting" }, -5)],
    ["number/currencyName", shape(tag, { ...usd, currencyDisplay: "name" }, -5)],
  ];
  for (const width of ["short", "long"] as const)
    for (let step = 0; step < 4; step++) {
      const written = parts({ notation: "compact", compactDisplay: width }, 1000 ** (step + 1));
      const at = written.findIndex(part => part.type === "compact");
      const space = written[at - 1].type === "literal" ? written[at - 1].value : "";
      found.push([`number/compact/${width}/${step}`, `${space}|${written[at].value}`]);
    }
  return found;
}

function dateWords(tag: string, names: Names): [string, string][] {
  const found: [string, string][] = [];
  for (const width of widths) {
    found.push([`date/months/${width}`, names.months[width].join("|")]);
    found.push([`date/weekdays/${width}`, names.weekdays[width].join("|")]);
    found.push([`date/eras/${width}`, names.eras[width].join("|")]);
    const flexible = (hour: number, minute: number) =>
      partOf(
        tag,
        { hour: "numeric", minute: "numeric", dayPeriod: width, hourCycle: "h12" },
        "dayPeriod",
        Date.UTC(2024, 0, 5, hour, minute),
      );
    found.push([`date/flexible/${width}`, Array.from({ length: 24 }, (_, hour) => flexible(hour, 1)).join("|")]);
    found.push([`date/noon/${width}`, flexible(12, 0)]);
  }
  const periods = [9, 15].map(hour =>
    partOf(tag, { hour: "numeric", hourCycle: "h12" }, "dayPeriod", Date.UTC(2024, 0, 5, hour)),
  );
  found.push(["date/periods", periods.join("|")]);
  found.push(["date/periodField", new Intl.DisplayNames(tag, { type: "dateTimeField" }).of("dayPeriod")!]);
  const cycle = new Intl.DateTimeFormat(tag, { hour: "numeric" }).resolvedOptions().hourCycle!;
  found.push(["date/hourCycle", cycle]);
  const zonedHours = (["short", "shortOffset"] as const).flatMap(timeZoneName =>
    (["numeric", undefined] as const).map(second => {
      const time = pattern(tag, names, { hour: "numeric", minute: "numeric", second, hourCycle: "h23", timeZoneName });
      return /\{hh?\}/i.exec(time)![0].length === 4 ? "{HH}" : "{H}";
    }),
  );
  found.push(["date/zonedHours", zonedHours.join("|")]);

  const zoned = (options: Intl.DateTimeFormatOptions) => pattern(tag, names, options);
  const styles = ["full", "long", "medium", "short"] as const;
  for (const [index, style] of styles.entries()) {
    const date = zoned({ dateStyle: style });
    found.push([`date/style/${index}`, date]);
    for (const hourCycle of ["h12", "h23"] as const) {
      let time = zoned({ timeStyle: style, hourCycle });
      if (hourCycle === "h23") time = time.replaceAll("{hh}", "{HH}").replaceAll("{h}", "{H}");
      found.push([`date/time/${hourCycle}/${index}`, time]);
    }
    const both = zoned({ dateStyle: style, timeStyle: style });
    const time = zoned({ timeStyle: style });
    found.push([`date/styleJoin/${index}`, both.replace(date, "{d}").replace(time, "{t}")]);
  }

  const join = (date: Intl.DateTimeFormatOptions, time: Intl.DateTimeFormatOptions) =>
    zoned({ ...date, ...time })
      .replace(zoned(date), "{d}")
      .replace(zoned(time), "{t}");
  const clock = { hour: "numeric", minute: "numeric" } as const;
  found.push(["date/join/long", join({ month: "long", day: "numeric" }, clock)]);
  found.push(["date/join/other", join({ month: "short", day: "numeric" }, clock)]);
  found.push(["date/join/weekday", join({ weekday: "long" }, { hour: "numeric" })]);
  return found;
}

function relativeWords(tag: string): [string, string][] {
  const found: [string, string][] = [];
  for (const style of widths)
    for (const unit of ["second", "minute", "hour", "day", "week", "month", "quarter", "year"] as const) {
      const always = new Intl.RelativeTimeFormat(tag, { style });
      const auto = new Intl.RelativeTimeFormat(tag, { style, numeric: "auto" });
      for (const [name, value] of [
        ["past/one", -1],
        ["past/other", -5],
        ["future/one", 1],
        ["future/other", 5],
      ] as const) {
        const parts = always.formatToParts(value, unit);
        const at = parts.findIndex(part => part.type === "integer");
        const literal = (part: Part | undefined) => (part?.type === "literal" ? part.value : "");
        found.push([`relative/${style}/${unit}/${name}`, `${literal(parts[at - 1])}|${literal(parts[at + 1])}`]);
      }
      for (const value of [-2, -1, 0, 1, 2]) {
        const word = auto.format(value, unit);
        if (word !== always.format(value, unit)) found.push([`relative/${style}/${unit}/${value}`, word]);
      }
    }
  return found;
}

function listWords(tag: string): [string, string][] {
  const found: [string, string][] = [];
  for (const type of ["conjunction", "disjunction", "unit"] as const)
    for (const style of widths) {
      const list = new Intl.ListFormat(tag, { type, style });
      const literals = (items: string[]) =>
        list.formatToParts(items).flatMap(part => (part.type === "literal" ? [part.value] : []));
      const [pair] = literals(["1", "2"]);
      const [middle, , end] = literals(["1", "2", "3", "4"]);
      found.push([`list/${type}/${style}`, [pair, middle, end].join("|")]);
    }
  return found;
}

function durationWords(tag: string): [string, string][] {
  const found: [string, string][] = [];
  const units = "years months weeks days hours minutes seconds milliseconds microseconds nanoseconds".split(" ");
  for (const style of widths)
    for (const unit of units)
      for (const [name, value] of [
        ["one", 1],
        ["other", 5],
      ] as const) {
        const format = new (Intl as any).DurationFormat(tag, { style });
        const parts: Part[] = format.formatToParts({ [unit]: value });
        const at = parts.findIndex(part => part.type === "unit");
        const space = parts[at - 1].type === "literal" ? parts[at - 1].value : "";
        found.push([`duration/${style}/${unit}/${name}`, `${space}|${parts[at].value}`]);
      }
  return found;
}

/**
 * The letters of `collation` in both forms, and every character that decomposes into one of them and further marks, with
 * what the root collator is given in their place.
 */
function collationWords(letters: [string, string][]): [string, string][] {
  if (!letters.length) return [];
  const rules = letters
    .map(([letter, like]) => [letter.normalize("NFD"), like] as const)
    .sort((a, b) => b[0].length - a[0].length);
  const found = new Map<string, string>();
  for (let code = 0; code < 0x30000; code++) {
    if (code >= 0xd800 && code < 0xe000) continue;
    const text = String.fromCodePoint(code);
    const whole = text.normalize("NFD");
    const rule = rules.find(([start]) => whole.startsWith(start));
    if (!rule) continue;
    const value = rule[1] + whole.slice(rule[0].length);
    found.set(text, value);
    if (whole === rule[0]) found.set(whole, value);
  }
  return [...found].map(([text, value]) => [`collation/${text}`, value]);
}

function words(language: Language, names: Names): string[] {
  const { tag, plural, collation } = language;
  const found = [
    ...numberWords(tag),
    ...dateWords(tag, names),
    ...relativeWords(tag),
    ...listWords(tag),
    ...durationWords(tag),
    ...collationWords(collation),
  ];
  for (const [type, categories] of Object.entries(plural)) {
    found.push([`plural/${type}`, categories.map(([category]) => category).join("|")]);
    for (const [category, rule] of categories) if (rule) found.push([`plural/${type}/${category}`, rule]);
  }
  return found
    .sort(([a], [b]) => Buffer.compare(Buffer.from(a), Buffer.from(b)))
    .map(([key, value]) => `${key}\t${value}`);
}

for (const language of languages) {
  const { code, tag } = language;
  const names = calendarNames(tag);
  write(`${code}-names.zst`, displayNames(tag));
  write(`${code}-dates.zst`, datePatterns(tag, names).concat(timePatterns(tag, names)));
  write(`${code}-currencies.zst`, currencies(tag));
  write(`${code}-words.zst`, words(language, names));
}
const lower = (zone: string) => zone.toLowerCase();
const zones = zoneNames("/usr/share/zoneinfo").sort((a, b) => (lower(a) < lower(b) ? -1 : 1));
const others = new Map(languages.slice(1).map(({ tag }) => [tag, [] as string[]]));
write("zone-list.zst", Intl.supportedValuesOf("timeZone"));
write("zones.zst", zones.map(zone => zoneLine(zone, others)));
for (const { code, tag } of languages.slice(1)) write(`${code}-zones.zst`, others.get(tag)!);

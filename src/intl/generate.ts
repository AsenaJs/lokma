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

/**
 * `zones.txt`, which is not packed: every program that prints a date reads it, and few of these need the reader of zstd.
 * First the names, each set once, then an empty line, then `zone;line of its names`. `=` stands for the name two columns
 * before it.
 */
function writeZones(lines: string[]) {
  const sets = new Map<string, number>();
  const zones = lines.map(line => {
    const [zone, ...columns] = line.split(";");
    const isSame = (name: string, at: number) => name && (at === 2 || at === 3) && name === columns[at - 2];
    const names = columns.map((name, at) => (isSame(name, at) ? "=" : name)).join(";");
    if (!sets.has(names)) sets.set(names, sets.size);
    return zone + ";" + sets.get(names);
  });
  const text = [...sets.keys(), "", ...zones].join("\n") + "\n";
  Bun.write(join(data, "zones.txt"), text);
  console.log("zones.txt", "lines", lines.length, "bytes", text.length);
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

type Part = { type: string; value: string; source?: string };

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
  const decimal = new Intl.NumberFormat(tag).formatRangeToParts(3, 5);
  found.push(["number/range", decimal.find(part => part.source === "shared")!.value]);
  found.push(["number/approximately", new Intl.NumberFormat(tag).formatRangeToParts(1, 1)[0].value]);
  const plurals = new Intl.PluralRules(tag, { minimumFractionDigits: 1 });
  found.push(["number/pluralZeros", plurals.select(1) === "one" ? "1" : "0"]);
  found.push(["number/rangeCategory", new Intl.PluralRules(tag).selectRange(0, 1) === "one" ? "end" : "other"]);
  return found;
}

const units =
  "acre bit byte celsius centimeter day degree fahrenheit fluid-ounce foot gallon gigabit gigabyte gram hectare hour inch kilobit kilobyte kilogram kilometer liter megabit megabyte meter microsecond mile mile-scandinavian milliliter millimeter millisecond minute month nanosecond ounce percent petabyte pound second stone terabit terabyte week yard year".split(
    " ",
  );

/** A unit pattern: `{s}` the sign, `{n}` the number. What is around them is the unit, without the space at its ends. */
function unitShape(tag: string, unit: string, unitDisplay: "short" | "narrow" | "long", value: number): string {
  const parts: Part[] = new Intl.NumberFormat(tag, { style: "unit", unit, unitDisplay }).formatToParts(value);
  let text = "";
  for (const { type, value } of parts) {
    if (type === "minusSign") text += "{s}";
    else if (type === "literal" || type === "unit") text += value;
    else if (!text.endsWith("{n}")) text += "{n}";
  }
  const split = text
    .split(/(\{[sn]\})/)
    .flatMap(piece => {
      if (piece === "{s}") return [["minusSign", "-"]];
      if (piece === "{n}") return [["integer", String(-value)]];
      const [, before, word, after] = /^(\s*)(.*?)(\s*)$/s.exec(piece)!;
      return [["literal", before], ["unit", word], ["literal", after]];
    })
    .filter(([, value]) => value);
  if (JSON.stringify(split) !== JSON.stringify(parts.map(part => [part.type, part.value])))
    throw new Error(`a unit that the pattern cannot carry: ${tag} ${unit} ${unitDisplay} ${JSON.stringify(parts)}`);
  return text;
}

/** The patterns of a unit for one and for others. */
function unitShapes(tag: string, unit: string, width: "short" | "narrow" | "long"): [string, string] {
  return [unitShape(tag, unit, width, -1), unitShape(tag, unit, width, -5)];
}

const joinedPlurals = ([one, other]: [string, string]) => (one === other ? one : `${one}|${other}`);

/**
 * The units, and what a unit becomes before `-per-` each of them (`{0}` is the pattern of the first one). A compound unit
 * that this does not give has a line of its own.
 */
function unitWords(tag: string): [string, string][] {
  const found: [string, string][] = [];
  for (const width of widths) {
    const simple = new Map(units.map(unit => [unit, unitShapes(tag, unit, width)]));
    for (const [unit, shapes] of simple) found.push([`unit/${width}/${unit}`, joinedPlurals(shapes)]);
    for (const per of units) {
      const template = unitShapes(tag, `acre-per-${per}`, width).map((shape, i) =>
        shape.replace(simple.get("acre")![i], "{0}"),
      ) as [string, string];
      found.push([`unitPer/${width}/${per}`, joinedPlurals(template)]);
      for (const unit of units) {
        const actual = unitShapes(tag, `${unit}-per-${per}`, width);
        if (actual.some((shape, i) => shape !== template[i].replace("{0}", simple.get(unit)![i])))
          found.push([`unit/${width}/${unit}-per-${per}`, joinedPlurals(actual)]);
      }
    }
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
  const zonedHours = (["short", "long", "shortOffset", "longOffset"] as const).flatMap(timeZoneName =>
    (["numeric", "2-digit"] as const).flatMap(minute =>
      ([undefined, "numeric", "2-digit"] as const).map(second => {
        const time = pattern(tag, names, { hour: "numeric", minute, second, hourCycle: "h23", timeZoneName });
        return /\{hh?\}/i.exec(time)![0].length === 4 ? "{HH}" : "{H}";
      }),
    ),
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

  const range = new Intl.DateTimeFormat(tag, { timeZone: "UTC", ...clock, year: "numeric", month: "long", day: "numeric" });
  const hours = range.formatRangeToParts(probe, Number(probe) + 12 * 3_600_000);
  const shared = hours.slice(0, hours.findIndex(part => part.source !== "shared"));
  const dateAlone = zoned({ year: "numeric", month: "long", day: "numeric" });
  found.push([
    "date/range/join",
    shared
      .map(part => letters(part.type, part.value, {}, names))
      .join("")
      .replace(dateAlone, ""),
  ]);
  for (const [index, dateStyle] of styles.entries()) {
    const parts = new Intl.DateTimeFormat(tag, { timeZone: "UTC", dateStyle, timeStyle: "medium" }).formatRangeToParts(
      probe,
      Number(probe) + 3_600_000,
    );
    const prefix = parts.slice(0, parts.findIndex(part => part.source !== "shared"));
    found.push([`date/range/style/${index}`, prefix.map(part => letters(part.type, part.value, {}, names)).join("")]);
  }
  const days = new Intl.DateTimeFormat(tag, { timeZone: "UTC" }).formatRangeToParts(probe, Number(probe) + 86_400_000);
  found.push(["date/range/separator", days.find(part => part.type === "literal" && part.source === "shared")!.value]);
  return found;
}

/** The patterns of the fields that a part of a range has: a zone name says which of the four it is. */
function rangeLetters(tag: string, part: Part, asked: Intl.DateTimeFormatOptions, names: Names): string {
  const { type, value } = part;
  const at = (lists: Record<string, string[]>, field: string) => {
    const found = widths.find(width => lists[width].includes(value));
    if (!found) throw new Error(`no ${field} is called ${value}`);
    return found;
  };
  switch (type) {
    case "era":
      return { long: "{GGGG}", short: "{G}", narrow: "{GGGGG}" }[at(names.eras, "era")];
    case "year":
      return value.length === 2 && asked.dateStyle !== "full" && asked.year !== "numeric" ? "{yy}" : "{y}";
    case "month":
      if (/^\d+$/.test(value)) return value.length === 2 && value.startsWith("0") ? "{MM}" : "{M}";
      return { long: "{MMMM}", short: "{MMM}", narrow: "{MMMMM}" }[at(names.months, "month")];
    case "weekday":
      return { long: "{EEEE}", short: "{E}", narrow: "{EEEEE}" }[at(names.weekdays, "weekday")];
    case "timeZoneName": {
      const kinds = zoneNameKinds(tag).filter(([, name]) => name === value);
      const wanted = ["{Z}", "{ZZZZ}", "{O}", "{OOOO}"][zoneNameOptions.findIndex(name => name === asked.timeZoneName) - 1];
      const kind = kinds.find(([code]) => code === wanted) ?? kinds[0];
      if (!kind) throw new Error("a zone name of no kind: " + value);
      return kind[0];
    }
  }
  return letters(type, value, asked, names);
}

const zoneNameOptions = [undefined, "short", "long", "shortOffset", "longOffset"] as const;
const rangeZone = "America/New_York";
const zoneNameKinds = (tag: string) =>
  (["short", "long", "shortOffset", "longOffset"] as const).map((timeZoneName, i) => [
    ["{Z}", "{ZZZZ}", "{O}", "{OOOO}"][i],
    partOf(tag, { timeZone: rangeZone, timeZoneName }, "timeZoneName", Date.UTC(2024, 0, 5, 12)),
  ]);

/**
 * How a range of two instants is written: nothing if it is written as the first one alone, `f` if it is the two of them
 * with the separator between, or what stands before both, the first, what stands between, the second and what stands
 * after both, with a tab between these.
 */
function rangeLine(
  tag: string,
  names: Names,
  options: Intl.DateTimeFormatOptions,
  a: number,
  b: number,
  separator: string,
): string {
  const format = new Intl.DateTimeFormat(tag, options);
  const parts = format.formatRangeToParts(a, b);
  if (parts.every(part => part.source === "shared")) return "";
  const clock = (text: string) => (options.hourCycle === "h23" ? text.replace(/\{(hh?)\}/g, (_, h) => `{${h.toUpperCase()}}`) : text);
  const written = (list: Part[]) => clock(list.map(part => rangeLetters(tag, part, options, names)).join(""));
  const segments: Part[][] = [[], [], [], [], []];
  let seen = 0;
  for (const part of parts) {
    const source = (part as Part & { source: string }).source;
    const next = source === "startRange" ? 1 : source === "endRange" ? 3 : seen === 0 ? 0 : seen <= 2 ? 2 : 4;
    if (next < seen) throw new Error("a range in an order that the line cannot carry: " + JSON.stringify(parts));
    segments[(seen = next)].push(part);
  }
  let lines = segments.map(written);
  for (const padded of ["{hh}", "{HH}"])
    if (lines.some(line => line.includes(padded))) lines = lines.map(line => line.replaceAll(padded.slice(1, 3) + "}", padded.slice(2)).replaceAll(padded[1] === "h" ? "{h}" : "{H}", padded));
  const [before, first, between, second, after] = lines;
  const alone = (time: number) => written(format.formatToParts(time));
  if (!before && !after && between === separator && first === alone(a) && second === alone(b)) return "f";
  return lines.join("\t");
}

/** The instants of the ranges with another date, the greatest field that differs first: era, year, month, day. */
const dateRanges = (() => {
  const first = Date.UTC(2024, 0, 5, 3, 4, 7);
  return [
    [new Date(first).setUTCFullYear(-5, 2, 7), first],
    [first, Date.UTC(2025, 1, 6, 4, 5, 8)],
    [first, Date.UTC(2024, 1, 6, 4, 5, 8)],
    [first, Date.UTC(2024, 0, 6, 4, 5, 8)],
  ];
})();

/** The same for the ranges of one day in `rangeZone`: half of the day, hour, minute, second, fraction of a second. */
const timeRanges = (() => {
  const first = Date.UTC(2024, 0, 5, 8, 4, 7, 100);
  return [
    [first, Date.UTC(2024, 0, 5, 20, 5, 8, 200)],
    [first, Date.UTC(2024, 0, 5, 9, 5, 8, 200)],
    [first, Date.UTC(2024, 0, 5, 8, 5, 8, 200)],
    [first, Date.UTC(2024, 0, 5, 8, 4, 8, 200)],
    [first, Date.UTC(2024, 0, 5, 8, 4, 7, 200)],
  ];
})();

/**
 * The lines of the ranges, in the order of `ranges` in `date.rs`: the dates of each set of date fields, the times of
 * each set of time fields with each kind of zone name, then the date styles and the time styles.
 */
function rangeLines(tag: string, names: Names, separator: string): string[] {
  const texts = [undefined, "narrow", "short", "long"] as const;
  const numbers = [undefined, "numeric", "2-digit"] as const;
  const months = [undefined, "numeric", "2-digit", "narrow", "short", "long"] as const;
  const styles = ["full", "long", "medium", "short"] as const;
  const lines: string[] = [];
  const add = (options: Intl.DateTimeFormatOptions, timeZone: string, ranges: number[][], empty: boolean) => {
    for (const [a, b] of ranges) lines.push(empty ? "" : rangeLine(tag, names, { timeZone, ...options }, a, b, separator));
  };
  for (const era of texts)
    for (const weekday of texts)
      for (const year of numbers)
        for (const month of months)
          for (const day of numbers)
            add({ era, weekday, year, month, day }, "UTC", dateRanges, !era && !weekday && !year && !month && !day);
  for (const hourCycle of ["h12", "h23"] as const)
    for (const hour of numbers)
      for (const minute of numbers)
        for (const second of numbers)
          for (const dayPeriod of [undefined, "short"] as const)
            for (const fractionalSecondDigits of [undefined, 1, 2, 3] as const) {
              const empty = !hour && !minute && !second && !dayPeriod && !fractionalSecondDigits;
              for (const timeZoneName of zoneNameOptions) {
                const options = { hourCycle, hour, minute, second, dayPeriod, fractionalSecondDigits, timeZoneName };
                add(options, rangeZone, timeRanges, empty);
              }
            }
  for (const dateStyle of styles) add({ dateStyle }, "UTC", dateRanges, false);
  for (const timeStyle of styles)
    for (const hourCycle of ["h12", "h23"] as const) add({ timeStyle, hourCycle }, rangeZone, timeRanges, false);
  return lines;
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
    ...unitWords(tag),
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

/**
 * Lines that repeat a lot, as a first line with two characters for each of them, which count from `0` in base 64, and
 * each different line once.
 */
function numbered(lines: string[]): string[] {
  const found = [...new Set(lines)];
  if (found.length > 64 * 64) throw new Error("more lines than two characters count");
  const places = new Map(found.map((line, place) => [line, place]));
  const index = lines.map(line => String.fromCharCode(48 + (places.get(line)! >> 6), 48 + (places.get(line)! & 63)));
  return [index.join(""), ...found];
}

for (const language of languages) {
  const { code, tag } = language;
  const names = calendarNames(tag);
  write(`${code}-names.zst`, displayNames(tag));
  write(`${code}-dates.zst`, datePatterns(tag, names).concat(timePatterns(tag, names)));
  write(`${code}-currencies.zst`, currencies(tag));
  const found = words(language, names);
  write(`${code}-words.zst`, found);
  const separator = found.find(line => line.startsWith("date/range/separator\t"))!.split("\t")[1];
  write(`${code}-ranges.zst`, numbered(rangeLines(tag, names, separator)));
}
const lower = (zone: string) => zone.toLowerCase();
const zones = zoneNames("/usr/share/zoneinfo").sort((a, b) => (lower(a) < lower(b) ? -1 : 1));
const others = new Map(languages.slice(1).map(({ tag }) => [tag, [] as string[]]));
write("zone-list.zst", Intl.supportedValuesOf("timeZone"));
writeZones(zones.map(zone => zoneLine(zone, others)));
for (const { code, tag } of languages.slice(1)) write(`${code}-zones.zst`, others.get(tag)!);

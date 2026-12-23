import { expect, test } from "bun:test";

const intl = Intl as any;
const segments = (text: string, granularity: string) =>
  [...new intl.Segmenter("en", { granularity }).segment(text)].map(({ segment }) => segment);

/** An object that gives `text` when it is made a string the first time, and throws after that. */
function once(text: string) {
  let count = 0;
  return {
    toString() {
      if (count++) throw new Error("asked twice");
      return text;
    },
  };
}

test("PluralRules takes BigInt, padding and an exponent", () => {
  expect(new intl.PluralRules("en").select(1n)).toBe("one");
  expect(new intl.PluralRules("en", { minimumIntegerDigits: 2 }).select(1)).toBe("one");
  expect(new intl.PluralRules("en", { notation: "scientific" }).select(1)).toBe("one");
  expect(new intl.PluralRules("en", { minimumFractionDigits: 1 }).select(1)).toBe("other");
});

test("options are read once and in order", () => {
  const thrower = (name: string, options: object) =>
    Object.defineProperty(options, name, {
      get() {
        throw new Error(name);
      },
    });
  expect(() => new intl.PluralRules("en", thrower("minimumFractionDigits", { minimumIntegerDigits: 0 }))).toThrow(
    RangeError,
  );
  expect(() => new intl.RelativeTimeFormat("en", thrower("style", { numberingSystem: "!" }))).toThrow(RangeError);
  let count = 0;
  const options = {
    get hourCycle() {
      return count++ ? "h23" : "h12";
    },
  };
  expect(new intl.Locale("en", options).toString()).toBe("en-u-hc-h12");
  expect(() => new intl.DurationFormat("en").format(thrower("minutes", { days: 1, hours: -1 }))).toThrow("minutes");
});

test("what is refused is made a string once", () => {
  expect(() => new intl.RelativeTimeFormat("en").format(1, once("bad"))).toThrow(RangeError);
  for (const type of ["region", "language", "dateTimeField"])
    expect(() => new intl.DisplayNames("en", { type }).of(once("!"))).toThrow(RangeError);
});

test("DisplayNames has no name when a part has none", () => {
  const language = new intl.DisplayNames("en", { type: "language" });
  expect(language.of("en-US")).toBe("American English");
  expect(language.of("en-Latn-US")).toBe("English (Latin, United States)");
  expect(language.of("en-QQ")).toBe("en-QQ");
  expect(new intl.DisplayNames("en", { type: "language", fallback: "none" }).of("en-QQ")).toBeUndefined();
  expect(new intl.DisplayNames("en", { type: "calendar" }).of("islamic")).toBe("Hijri Calendar");
});

test("Segmenter", () => {
  expect(segments("iPhone을 3개", "word")).toEqual(["iPhone", "을", " ", "3", "개"]);
  expect(segments("Ab.; Cd! E", "sentence")).toEqual(["Ab.; Cd! ", "E"]);
  expect(segments("\u0915" + "\u094d".repeat(20000), "grapheme")).toHaveLength(1);
});

test("Segmenter beyond the basic plane and across a non-joiner", () => {
  expect(segments("A!\u{E0100} B", "sentence")).toEqual(["A!\u{E0100} ", "B"]);
  expect(segments("\u0915\u094d\u0915", "grapheme")).toHaveLength(1);
  expect(segments("\u0915\u094d\u200c\u0915", "grapheme")).toHaveLength(2);
});

test("a replaced method of NumberFormat is not called", () => {
  const relative = new intl.RelativeTimeFormat("en");
  const prototype = Intl.NumberFormat.prototype;
  const { formatToParts } = prototype;
  prototype.formatToParts = () => {
    throw new Error("called");
  };
  try {
    expect(relative.format(2, "day")).toBe("in 2 days");
    expect(new intl.DurationFormat("en").format({ days: 2 })).toBe("2 days");
  } finally {
    prototype.formatToParts = formatToParts;
  }
});

test("Locale", () => {
  const minimal = (tag: string) => new intl.Locale(tag).minimize().toString();
  expect(["zh-Hant-CN", "zh-Hans-TW", "sr-Latn-RS", "sr-Latn-ME", "en-Latn-US"].map(minimal)).toEqual([
    "zh-Hant-CN",
    "zh-Hans-TW",
    "sr-Latn",
    "sr-ME",
    "en",
  ]);
  const digits = (tag: string) => new intl.Locale(tag).getNumberingSystems().join();
  expect(["fa-IR", "ar-EG", "ar-MA", "bn", "bn-IN", "uz-Arab", "tr"].map(digits)).toEqual([
    "arabext",
    "arab",
    "latn",
    "beng",
    "latn",
    "arabext",
    "latn",
  ]);
  expect(["fr-CA", "en-CA", "en-001"].map(tag => new intl.Locale(tag).getHourCycles()[0])).toEqual([
    "h23",
    "h12",
    "h12",
  ]);
  expect(new intl.Locale("en-US-u-rg-gbzzzz").getWeekInfo().firstDay).toBe(1);
  expect(new intl.Locale("en-US-u-rg-gbzzzz").getHourCycles()).toEqual(["h23"]);
  for (const firstDayOfWeek of ["01", " 1", "1.0"])
    expect(() => new intl.Locale("en", { firstDayOfWeek })).toThrow(RangeError);
  expect(new intl.Locale("en", { firstDayOfWeek: 0 }).firstDayOfWeek).toBe("sun");
});

test("a Locale in a list is not asked for its string", () => {
  const locale = new intl.Locale("en-gb");
  locale.toString = () => {
    throw new Error("asked");
  };
  expect(intl.getCanonicalLocales(["tr", locale])).toEqual(["tr", "en-GB"]);
});

test("DurationFormat", () => {
  const options = { style: "long", milliseconds: "numeric", fractionalDigits: 0 };
  expect(new intl.DurationFormat("en", options).format({ seconds: 1, milliseconds: 500 })).toBe("1 second");
  const resolved = new intl.DurationFormat("en", { milliseconds: "numeric", microsecondsDisplay: "always" });
  expect(resolved.resolvedOptions()).toMatchObject({ millisecondsDisplay: "always", microsecondsDisplay: "always" });
  expect(new intl.DurationFormat("en").format(Object.assign(() => {}, { days: 1 }))).toBe("1 day");
  expect(() => intl.DurationFormat.prototype.format.call({ formatToParts: () => [] }, {})).toThrow(TypeError);
});

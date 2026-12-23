const ObjectDefineProperty = Object.defineProperty;
const { apply } = Reflect;
const { exec } = RegExp.prototype;

function define(object, name, value) {
  ObjectDefineProperty(object, name, { __proto__: null, value, writable: true, configurable: true });
}

function defineIntl(intl, displayName) {
  const { getCanonicalLocales, NumberFormat } = intl;
  const supported = NumberFormat.supportedLocalesOf;
  const { formatToParts, resolvedOptions } = NumberFormat.prototype;
  const formatOf = Object.getOwnPropertyDescriptor(NumberFormat.prototype, "format").get;
  const englishTag = /^en(-|$)/;

  function resolveLocale(locales) {
    for (const tag of getCanonicalLocales(locales))
      if (englishTag.test(tag)) return /^en-US(-|$)/.test(tag) ? "en-US" : "en";
    return "en-US";
  }

  function objectOptions(options) {
    if (options === undefined) return { __proto__: null };
    if (options === null || (typeof options !== "object" && typeof options !== "function"))
      throw new TypeError("options must be an object");
    return options;
  }

  function coerceOptions(options) {
    if (options === undefined) return { __proto__: null };
    if (options === null) throw new TypeError("options must not be null");
    return Object(options);
  }

  function choice(options, name, values, fallback) {
    const value = options[name];
    if (value === undefined) return fallback;
    const text = `${value}`;
    if (!values.includes(text)) throw new RangeError(`${name} must be one of "${values.join('", "')}"`);
    return text;
  }

  const readMatcher = options => choice(options, "localeMatcher", ["lookup", "best fit"], "best fit");
  const styles = ["long", "short", "narrow"];

  function add(Class, name, hasSupportedLocales) {
    ObjectDefineProperty(Class.prototype, Symbol.toStringTag, {
      __proto__: null,
      value: `Intl.${name}`,
      configurable: true,
    });
    if (hasSupportedLocales) {
      const { supportedLocalesOf } = {
        supportedLocalesOf(locales, options = undefined) {
          return supported(locales, options);
        },
      };
      define(Class, "supportedLocalesOf", supportedLocalesOf);
    }
    define(intl, name, Class);
  }

  const digitOptions = [
    "minimumIntegerDigits",
    "minimumFractionDigits",
    "maximumFractionDigits",
    "minimumSignificantDigits",
    "maximumSignificantDigits",
  ];
  const roundingOptions = ["roundingIncrement", "roundingMode", "roundingPriority", "trailingZeroDisplay"];

  function cardinalCategory(text) {
    return /^0*1(E0)?$/.test(text) ? "one" : "other";
  }

  function ordinalCategory(text) {
    const value = Number(text);
    const units = value % 10;
    const hundreds = value % 100;
    if (units === 1 && hundreds !== 11) return "one";
    if (units === 2 && hundreds !== 12) return "two";
    if (units === 3 && hundreds !== 13) return "few";
    return "other";
  }

  const numberOf = value => (typeof value === "bigint" ? Number(value) : +value);

  class PluralRules {
    #locale;
    #type;
    #numbers;

    constructor(locales = undefined, options = undefined) {
      const locale = resolveLocale(locales);
      const given = coerceOptions(options);
      readMatcher(given);
      const type = choice(given, "type", ["cardinal", "ordinal"], "cardinal");
      const notation = choice(given, "notation", ["standard", "scientific", "engineering", "compact"], "standard");
      const compactDisplay = choice(given, "compactDisplay", ["short", "long"], "short");
      const passed = { __proto__: null, useGrouping: false, notation, compactDisplay };
      for (const name of digitOptions.concat(roundingOptions))
        ObjectDefineProperty(passed, name, { __proto__: null, get: () => given[name] });
      this.#locale = locale;
      this.#type = type;
      this.#numbers = new NumberFormat("en-US", passed);
    }

    #category(value) {
      if (!Number.isFinite(value)) return "other";
      let text = apply(formatOf, this.#numbers, [])(value);
      if (text[0] === "-") text = text.slice(1);
      return this.#type === "ordinal" ? ordinalCategory(text) : cardinalCategory(text);
    }

    select(value) {
      this.#type;
      return this.#category(numberOf(value));
    }

    selectRange(start, end) {
      this.#numbers;
      if (start === undefined || end === undefined) throw new TypeError("selectRange needs a start and an end");
      const first = numberOf(start);
      const last = numberOf(end);
      if (first !== first || last !== last) throw new RangeError("selectRange does not take NaN");
      return "other";
    }

    resolvedOptions() {
      const type = this.#type;
      const digits = apply(resolvedOptions, this.#numbers, []);
      const result = { locale: this.#locale, type, notation: digits.notation };
      if (digits.compactDisplay !== undefined) result.compactDisplay = digits.compactDisplay;
      for (const name of digitOptions) if (digits[name] !== undefined) result[name] = digits[name];
      result.pluralCategories = type === "ordinal" ? ["one", "two", "few", "other"] : ["one", "other"];
      for (const name of roundingOptions) result[name] = digits[name];
      return result;
    }
  }
  add(PluralRules, "PluralRules", true);

  function stringList(list) {
    const strings = [];
    if (list === undefined) return strings;
    for (const item of list) {
      if (typeof item !== "string") throw new TypeError("Intl.ListFormat takes strings only");
      strings.push(item);
    }
    return strings;
  }

  const listPatterns = {
    __proto__: null,
    conjunction: {
      long: [" and ", ", ", ", and "],
      short: [" & ", ", ", ", & "],
      narrow: [", ", ", ", ", "],
    },
    disjunction: {
      long: [" or ", ", ", ", or "],
      short: [" or ", ", ", ", or "],
      narrow: [" or ", ", ", ", or "],
    },
    unit: {
      long: [", ", ", ", ", "],
      short: [", ", ", ", ", "],
      narrow: [" ", " ", " "],
    },
  };

  function listParts(list, [pair, middle, end]) {
    const parts = [];
    for (let i = 0; i < list.length; i++) {
      if (i > 0)
        parts.push({ type: "literal", value: list.length === 2 ? pair : i === list.length - 1 ? end : middle });
      parts.push({ type: "element", value: list[i] });
    }
    return parts;
  }

  const numberingSystemType = /^[a-z\d]{3,8}(-[a-z\d]{3,8})*$/i;

  function readNumberingSystem(options) {
    const value = options.numberingSystem;
    if (value === undefined) return undefined;
    const text = `${value}`;
    if (!numberingSystemType.test(text)) throw new RangeError(`invalid numberingSystem "${text}"`);
    return text;
  }

  const joinParts = parts => parts.map(part => part.value).join("");

  class ListFormat {
    #locale;
    #type;
    #style;

    constructor(locales = undefined, options = undefined) {
      const locale = resolveLocale(locales);
      const given = objectOptions(options);
      readMatcher(given);
      this.#type = choice(given, "type", ["conjunction", "disjunction", "unit"], "conjunction");
      this.#style = choice(given, "style", styles, "long");
      this.#locale = locale;
    }

    format(list) {
      const pattern = listPatterns[this.#type][this.#style];
      return joinParts(listParts(stringList(list), pattern));
    }

    formatToParts(list) {
      const pattern = listPatterns[this.#type][this.#style];
      return listParts(stringList(list), pattern);
    }

    resolvedOptions() {
      return { locale: this.#locale, type: this.#type, style: this.#style };
    }
  }
  add(ListFormat, "ListFormat", true);

  const timeUnits = ["second", "minute", "hour", "day", "week", "month", "quarter", "year"];
  const shortUnits = {
    __proto__: null,
    second: ["sec.", "sec."],
    minute: ["min.", "min."],
    hour: ["hr.", "hr."],
    day: ["day", "days"],
    week: ["wk.", "wk."],
    month: ["mo.", "mo."],
    quarter: ["qtr.", "qtrs."],
    year: ["yr.", "yr."],
  };
  const narrowUnits = {
    __proto__: null,
    second: "s",
    minute: "m",
    hour: "h",
    day: "d",
    week: "w",
    month: "mo",
    quarter: "q",
    year: "y",
  };

  function relativeWord(value, unit, style) {
    if (unit === "second") return value === 0 ? "now" : undefined;
    if (unit === "minute" || unit === "hour") return value === 0 ? `this ${unit}` : undefined;
    if (value !== -1 && value !== 0 && value !== 1) return undefined;
    if (unit === "day") return ["yesterday", "today", "tomorrow"][value + 1];
    const name = style === "long" ? unit : shortUnits[unit][0];
    return `${["last", "this", "next"][value + 1]} ${name}`;
  }

  class RelativeTimeFormat {
    #locale;
    #style;
    #numeric;
    #numbers;

    constructor(locales = undefined, options = undefined) {
      const locale = resolveLocale(locales);
      const given = coerceOptions(options);
      readMatcher(given);
      const numberingSystem = readNumberingSystem(given);
      this.#style = choice(given, "style", styles, "long");
      this.#numeric = choice(given, "numeric", ["always", "auto"], "always");
      this.#locale = locale;
      this.#numbers = new NumberFormat("en-US", { __proto__: null, numberingSystem });
    }

    #parts(value, unit) {
      const style = this.#style;
      const number = +value;
      const given = `${unit}`;
      const name = given.endsWith("s") ? given.slice(0, -1) : given;
      if (!timeUnits.includes(name)) throw new RangeError(`invalid time unit "${given}"`);
      if (!Number.isFinite(number)) throw new RangeError("the value of a relative time must be finite");
      const isPast = number < 0 || Object.is(number, -0);
      const parts = apply(formatToParts, this.#numbers, [Math.abs(number)]);
      const isOne = parts.length === 1 && parts[0].value === "1";
      if (this.#numeric === "auto" && parts.length === 1) {
        const rounded = Number(parts[0].value);
        const word = relativeWord(isPast && rounded ? -rounded : rounded, name, style);
        if (word !== undefined) return [{ type: "literal", value: word }];
      }
      for (const part of parts) part.unit = name;
      let label;
      if (style === "narrow") label = narrowUnits[name];
      else if (style === "short") label = ` ${shortUnits[name][isOne ? 0 : 1]}`;
      else label = isOne ? ` ${name}` : ` ${name}s`;
      if (isPast) parts.push({ type: "literal", value: `${label} ago` });
      else {
        parts.unshift({ type: "literal", value: "in " });
        parts.push({ type: "literal", value: label });
      }
      return parts.filter(part => part.value !== "");
    }

    format(value, unit) {
      return joinParts(this.#parts(value, unit));
    }

    formatToParts(value, unit) {
      return this.#parts(value, unit);
    }

    resolvedOptions() {
      return { locale: this.#locale, style: this.#style, numeric: this.#numeric, numberingSystem: "latn" };
    }
  }
  add(RelativeTimeFormat, "RelativeTimeFormat", true);

  const languageTag =
    /^([a-z]{2,3}|[a-z]{5,8})(-[A-Z][a-z]{3})?(-[A-Z]{2}|-\d{3})?((?:-(?:[a-z\d]{5,8}|\d[a-z\d]{3}))*)(-.*)?$/;
  const codePatterns = {
    __proto__: null,
    region: /^([a-z]{2}|\d{3})$/i,
    script: /^[a-z]{4}$/i,
    currency: /^[a-z]{3}$/i,
    calendar: /^[a-z\d]{3,8}(-[a-z\d]{3,8})*$/i,
  };
  const dateTimeFields = [
    "era",
    "year",
    "quarter",
    "month",
    "weekOfYear",
    "weekday",
    "day",
    "dayPeriod",
    "hour",
    "minute",
    "second",
    "timeZoneName",
  ];

  class DisplayNames {
    #locale;
    #style;
    #type;
    #fallback;
    #languageDisplay;

    constructor(locales, options) {
      const locale = resolveLocale(locales);
      if (options === undefined) throw new TypeError("Intl.DisplayNames needs options with a type");
      const given = objectOptions(options);
      readMatcher(given);
      this.#style = choice(given, "style", styles, "long");
      const type = choice(
        given,
        "type",
        ["language", "region", "script", "currency", "calendar", "dateTimeField"],
        undefined,
      );
      if (type === undefined) throw new TypeError("Intl.DisplayNames needs a type");
      this.#fallback = choice(given, "fallback", ["code", "none"], "code");
      this.#languageDisplay = choice(given, "languageDisplay", ["dialect", "standard"], "dialect");
      this.#type = type;
      this.#locale = locale;
    }

    #name(type, code) {
      const style = this.#style;
      return (style === "long" ? undefined : displayName(`${style}/${type};${code}`)) ?? displayName(`${type};${code}`);
    }

    #language(code) {
      const found = languageTag.exec(code);
      if (found[4]) return undefined;
      const isDialect = this.#languageDisplay === "dialect";
      const base = found[1];
      let script = found[2]?.slice(1);
      let region = found[3]?.slice(1);
      let name;
      if (isDialect) {
        if (script !== undefined && region !== undefined) name = this.#name("language", `${base}-${script}-${region}`);
        if (name !== undefined) script = region = undefined;
        else if (script === undefined || region === undefined) {
          name = this.#name("language", `${base}-${script ?? region}`);
          if (name !== undefined) script = region = undefined;
        }
      }
      name ??= this.#name("language", base);
      if (name === undefined) return undefined;
      const rest = [];
      if (script !== undefined) rest.push(this.#name("script", script));
      if (region !== undefined) rest.push(this.#name("region", region));
      if (rest.includes(undefined)) return undefined;
      return rest.length ? `${name} (${rest.join(", ")})` : name;
    }

    of(code) {
      const type = this.#type;
      const given = `${code}`;
      let text = given;
      let name;
      if (type === "language") {
        if (text.includes("_") || !languageTag.test((text = getCanonicalLocales(text)[0])) || languageTag.exec(text)[5])
          throw new RangeError(`invalid language code "${given}"`);
        name = this.#language(text);
      } else if (type === "dateTimeField") {
        if (!dateTimeFields.includes(text)) throw new RangeError(`invalid date field "${given}"`);
        name = this.#name(type, text);
      } else {
        if (!codePatterns[type].test(text)) throw new RangeError(`invalid ${type} code "${given}"`);
        if (type === "region" || type === "currency") text = text.toUpperCase();
        else if (type === "script") text = text[0].toUpperCase() + text.slice(1).toLowerCase();
        else text = text.toLowerCase();
        name = this.#name(type, text);
      }
      return name ?? (this.#fallback === "code" ? text : undefined);
    }

    resolvedOptions() {
      const result = { locale: this.#locale, style: this.#style, type: this.#type, fallback: this.#fallback };
      if (this.#type === "language") result.languageDisplay = this.#languageDisplay;
      return result;
    }
  }
  add(DisplayNames, "DisplayNames", true);

  let graphemePattern;

  function grapheme() {
    if (graphemePattern) return graphemePattern;
    let lv = "";
    for (let code = 0xac00; code <= 0xd7a3; code += 28) lv += String.fromCharCode(code);
    const hangulL = "[\\u1100-\\u115f\\ua960-\\ua97c]";
    const hangulV = "[\\u1160-\\u11a7\\ud7b0-\\ud7c6]";
    const hangulT = "[\\u11a8-\\u11ff\\ud7cb-\\ud7fb]";
    const hangul = `(?:${hangulL}*(?:${hangulV}+|[${lv}]${hangulV}*|[[\\uac00-\\ud7a3]--[${lv}]])${hangulT}*|${hangulL}+|${hangulT}+)`;
    const control = "[[\\p{Cc}\\p{Cf}\\p{Zl}\\p{Zp}]--[\\u200c\\u200d\\p{Grapheme_Extend}]]";
    const extend = "[\\p{Grapheme_Extend}\\p{Emoji_Modifier}]";
    const mark = "[\\p{Grapheme_Extend}\\p{Emoji_Modifier}\\p{Mc}\\u200d\\u0e33\\u0eb3]";
    const prepend =
      "[\\u0600-\\u0605\\u06dd\\u070f\\u0890\\u0891\\u08e2\\u0d4e\\u{110bd}\\u{110cd}\\u{111c2}\\u{111c3}\\u{1193f}\\u{11941}\\u{11a3a}\\u{11a84}-\\u{11a89}\\u{11d46}\\u{11f02}]";
    const consonant =
      "[\\u0915-\\u0939\\u0958-\\u095f\\u0978-\\u097f\\u0995-\\u09a8\\u09aa-\\u09b0\\u09b2\\u09b6-\\u09b9\\u09dc\\u09dd\\u09df\\u09f0\\u09f1\\u0a95-\\u0aa8\\u0aaa-\\u0ab0\\u0ab2\\u0ab3\\u0ab5-\\u0ab9\\u0b15-\\u0b28\\u0b2a-\\u0b30\\u0b32\\u0b33\\u0b35-\\u0b39\\u0c15-\\u0c28\\u0c2a-\\u0c39\\u0d15-\\u0d3a]";
    const virama = "[\\u094d\\u09cd\\u0acd\\u0b4d\\u0c4d\\u0d4d]";
    const joiner = `(?:(?!\\u200c)${extend}|\\u200d)`;
    const conjunct = `${consonant}(?:(?:(?!${virama})${joiner})*${virama}${joiner}*${consonant})+`;
    const pictographic = `\\p{Extended_Pictographic}(?:${extend}*\\u200d\\p{Extended_Pictographic})*`;
    const flag = "\\p{Regional_Indicator}{1,2}";
    const core = `(?:${hangul}|${flag}|${pictographic}|${conjunct}|[^\\r\\n${control}])`;
    graphemePattern = new RegExp(`\\r\\n|${prepend}*${core}${mark}*|${prepend}+|[^]`, "vy");
    return graphemePattern;
  }

  function graphemeEnd(text, start) {
    const pattern = grapheme();
    pattern.lastIndex = start;
    apply(exec, pattern, [text]);
    return pattern.lastIndex;
  }

  let wordClasses;
  const knownWordClasses = [];

  function wordClass(code) {
    return code < 0x800 ? (knownWordClasses[code] ??= findWordClass(code)) : findWordClass(code);
  }

  function findWordClass(code) {
    wordClasses ??= [
      ["CR", /\r/],
      ["LF", /\n/],
      ["NL", /[\x0b\x0c\x85\u2028\u2029]/],
      ["ZWJ", /\u200d/],
      ["EX", /[\p{Grapheme_Extend}\p{M}\p{Emoji_Modifier}]/u],
      ["NU", /[\p{Nd}\u066b\u0600-\u0605\u06dd\u0890\u0891\u08e2\u{110bd}\u{110cd}]/u],
      ["FO", /(?!\u200b)\p{Cf}/u],
      ["RI", /\p{Regional_Indicator}/u],
      ["KA", /[\p{sc=Katakana}\u3031-\u3035\u309b\u309c\u30a0\u30fc\uff70]/u],
      ["HL", /(?=\p{sc=Hebrew})\p{L}/u],
      ["SQ", /'/],
      ["DQ", /"/],
      ["MNL", /[.\u2018\u2019\u2024\ufe52\uff07\uff0e]/],
      ["ML", /[:\xb7\u0387\u055f\u05f4\u2027\ufe13]/],
      ["MN", /[,;\u037e\u0589\u060c\u060d\u066c\u07f8\u2044\ufe10\ufe14\ufe50\ufe54\uff0c\uff1b]/],
      ["EXNL", /[\p{Pc}\u202f]/u],
      ["WS", /(?![\xa0\u2007\u202f])\p{Zs}/u],
      ["HS", /[\uac00-\ud7a3]/],
      ["LE", /(?![\p{Ideographic}\p{sc=Hiragana}\p{sc=Thai}\p{sc=Lao}\p{sc=Khmer}\p{sc=Myanmar}])\p{Alphabetic}/u],
    ];
    const character = String.fromCodePoint(code);
    for (const [name, pattern] of wordClasses) if (pattern.test(character)) return name;
    return "";
  }

  const isIgnored = name => name === "EX" || name === "FO" || name === "ZWJ";
  const isLetter = name => name === "LE" || name === "HL";
  const isMidLetter = name => name === "ML" || name === "MNL" || name === "SQ";
  const isMidNumber = name => name === "MN" || name === "MNL" || name === "SQ";
  const isNewline = name => name === "CR" || name === "LF" || name === "NL";
  const sizeOf = code => (code > 0xffff ? 2 : 1);

  function nextWordClass(text, index) {
    while (index < text.length) {
      const code = text.codePointAt(index);
      const name = wordClass(code);
      if (!isIgnored(name)) return name;
      index += sizeOf(code);
    }
    return undefined;
  }

  function wordEnd(text, start) {
    const first = text.codePointAt(start);
    let index = start + sizeOf(first);
    let raw = wordClass(first);
    let last = raw;
    let before;
    let flags = raw === "RI" ? 1 : 0;
    while (index < text.length) {
      const code = text.codePointAt(index);
      const name = wordClass(code);
      const size = sizeOf(code);
      let joins;
      if (raw === "CR" && name === "LF") joins = true;
      else if (isNewline(raw) || isNewline(name)) joins = false;
      else if (raw === "ZWJ" && /\p{Extended_Pictographic}/u.test(String.fromCodePoint(code))) joins = true;
      else if (raw === "WS" && name === "WS") joins = true;
      else if (isIgnored(name)) {
        raw = name;
        index += size;
        continue;
      } else {
        const after = () => nextWordClass(text, index + size);
        joins =
          (isLetter(last) && isLetter(name)) ||
          (isLetter(last) && isMidLetter(name) && isLetter(after())) ||
          (isLetter(before) && isMidLetter(last) && isLetter(name)) ||
          (last === "HL" && name === "SQ") ||
          (last === "HL" && name === "DQ" && after() === "HL") ||
          (before === "HL" && last === "DQ" && name === "HL") ||
          (last === "NU" && (name === "NU" || isLetter(name))) ||
          (isLetter(last) && name === "NU") ||
          (before === "NU" && isMidNumber(last) && name === "NU") ||
          (last === "NU" && isMidNumber(name) && after() === "NU") ||
          (last === "KA" && name === "KA") ||
          (last === "HS" && name === "HS") ||
          ((isLetter(last) || last === "NU" || last === "KA" || last === "EXNL") && name === "EXNL") ||
          (last === "EXNL" && (isLetter(name) || name === "NU" || name === "KA")) ||
          (last === "RI" && name === "RI" && flags % 2 === 1);
      }
      if (!joins) break;
      before = last;
      raw = last = name;
      if (name === "RI") flags++;
      index += size;
    }
    return index;
  }

  const paragraphEnd = /[\r\n\x85\u2028\u2029]/;
  const aTerm = /[.\u2024\ufe52\uff0e]/;
  const sTerm = /(?![.\u2024\ufe52\uff0e])\p{Sentence_Terminal}/u;
  const closer = /[\p{Ps}\p{Pe}\p{Pi}\p{Pf}"']/u;
  const space = /(?![\r\n\x85\u2028\u2029])\s/;
  const continuation =
    /[,;\-:\u037e\u055d\u060c\u060d\u07f8\u1802\u1808\u2013\u2014\u3001\ufe10\ufe11\ufe13\ufe14\ufe31\ufe32\ufe50\ufe51\ufe54\ufe55\ufe58\ufe63\uff0c\uff0d\uff1a\uff1b\uff64]/;
  const ignored = /(?![\u0600-\u0605\u06dd\u0890\u0891\u08e2])[\p{M}\p{Cf}]/u;

  function sentenceEnd(text, start) {
    let index = start;
    let previous = "";
    const characterAt = position => String.fromCodePoint(text.codePointAt(position));
    const skip = pattern => {
      while (index < text.length) {
        const character = characterAt(index);
        if (!pattern.test(character) && !ignored.test(character)) break;
        index += character.length;
      }
    };
    const paragraph = () => {
      if (text[index] === "\r" && text[index + 1] === "\n") index++;
      return index + 1;
    };
    while (index < text.length) {
      const character = characterAt(index);
      if (paragraphEnd.test(character)) return paragraph();
      const isATerm = aTerm.test(character);
      if (!isATerm && !sTerm.test(character)) {
        if (!ignored.test(character)) previous = character;
        index += character.length;
        continue;
      }
      index += character.length;
      skip(ignored);
      if (isATerm) {
        const next = text.slice(index, index + 2);
        if (/^[\p{Nd}\u066b\u066c\u0600-\u0605\u06dd\u0890\u0891\u08e2]/u.test(next)) continue;
        if (/[\p{Lu}\p{Ll}]/u.test(previous) && /^\p{Lu}/u.test(next)) continue;
      }
      previous = character;
      skip(closer);
      skip(space);
      if (index >= text.length) return index;
      const following = characterAt(index);
      if (paragraphEnd.test(following)) return paragraph();
      if (continuation.test(following) || aTerm.test(following) || sTerm.test(following)) continue;
      if (isATerm) {
        let ahead = index;
        while (ahead < text.length) {
          const found = characterAt(ahead);
          if (/\p{L}/u.test(found) || paragraphEnd.test(found) || aTerm.test(found) || sTerm.test(found)) break;
          ahead += found.length;
        }
        if (ahead < text.length && /^\p{Ll}/u.test(text.slice(ahead, ahead + 2))) continue;
      }
      return index;
    }
    return index;
  }

  const segmentEnds = { __proto__: null, grapheme: graphemeEnd, word: wordEnd, sentence: sentenceEnd };

  function segmentData(text, start, end, granularity) {
    const segment = text.slice(start, end);
    const data = { segment, index: start, input: text };
    if (granularity === "word")
      data.isWordLike = /[\p{Alphabetic}\p{N}\u066b\u0600-\u0605\u06dd\u0890\u0891\u08e2]/u.test(segment);
    return data;
  }

  let makeSegments;

  class Segments {
    #text;
    #granularity;
    #boundary = 0;

    static {
      makeSegments = (text, granularity) => {
        const segments = new Segments();
        segments.#text = text;
        segments.#granularity = granularity;
        return segments;
      };
    }

    containing(index) {
      const text = this.#text;
      const granularity = this.#granularity;
      const wanted = Math.trunc(+index) || 0;
      if (wanted < 0 || wanted >= text.length) return undefined;
      const next = segmentEnds[granularity];
      let start = this.#boundary <= wanted ? this.#boundary : 0;
      for (;;) {
        const end = next(text, start);
        if (wanted < end) {
          this.#boundary = start;
          return segmentData(text, start, end, granularity);
        }
        start = end;
      }
    }

    [Symbol.iterator]() {
      return makeIterator(this.#text, this.#granularity);
    }
  }
  delete Segments.prototype.constructor;

  let makeIterator;

  class SegmentIterator {
    #text;
    #granularity;
    #position;

    static {
      makeIterator = (text, granularity) => {
        const iterator = new SegmentIterator();
        iterator.#text = text;
        iterator.#granularity = granularity;
        iterator.#position = 0;
        return iterator;
      };
    }

    next() {
      const text = this.#text;
      const start = this.#position;
      if (start >= text.length) return { value: undefined, done: true };
      const end = segmentEnds[this.#granularity](text, start);
      this.#position = end;
      return { value: segmentData(text, start, end, this.#granularity), done: false };
    }
  }
  delete SegmentIterator.prototype.constructor;
  const arrayIteratorPrototype = Object.getPrototypeOf([][Symbol.iterator]());
  Object.setPrototypeOf(SegmentIterator.prototype, Object.getPrototypeOf(arrayIteratorPrototype));
  ObjectDefineProperty(SegmentIterator.prototype, Symbol.toStringTag, {
    __proto__: null,
    value: "Segmenter String Iterator",
    configurable: true,
  });

  class Segmenter {
    #locale;
    #granularity;

    constructor(locales = undefined, options = undefined) {
      const locale = resolveLocale(locales);
      const given = objectOptions(options);
      readMatcher(given);
      this.#granularity = choice(given, "granularity", ["grapheme", "word", "sentence"], "grapheme");
      this.#locale = locale;
    }

    segment(string) {
      const granularity = this.#granularity;
      return makeSegments(`${string}`, granularity);
    }

    resolvedOptions() {
      return { locale: this.#locale, granularity: this.#granularity };
    }
  }
  add(Segmenter, "Segmenter", true);

  const likelyLanguages =
    "af:Latn:ZA am:Ethi:ET ar:Arab:EG as:Beng:IN az:Latn:AZ be:Cyrl:BY bg:Cyrl:BG bn:Beng:BD bs:Latn:BA ca:Latn:ES cs:Latn:CZ cy:Latn:GB da:Latn:DK de:Latn:DE el:Grek:GR en:Latn:US es:Latn:ES et:Latn:EE eu:Latn:ES fa:Arab:IR fi:Latn:FI fil:Latn:PH fr:Latn:FR ga:Latn:IE gl:Latn:ES gu:Gujr:IN he:Hebr:IL hi:Deva:IN hr:Latn:HR hu:Latn:HU hy:Armn:AM id:Latn:ID is:Latn:IS it:Latn:IT ja:Jpan:JP ka:Geor:GE kk:Cyrl:KZ km:Khmr:KH kn:Knda:IN ko:Kore:KR ky:Cyrl:KG lo:Laoo:LA lt:Latn:LT lv:Latn:LV mk:Cyrl:MK ml:Mlym:IN mn:Cyrl:MN mr:Deva:IN ms:Latn:MY my:Mymr:MM nb:Latn:NO ne:Deva:NP nl:Latn:NL nn:Latn:NO no:Latn:NO or:Orya:IN pa:Guru:IN pl:Latn:PL ps:Arab:AF pt:Latn:BR ro:Latn:RO ru:Cyrl:RU si:Sinh:LK sk:Latn:SK sl:Latn:SI sq:Latn:AL sr:Cyrl:RS sv:Latn:SE sw:Latn:TZ ta:Taml:IN te:Telu:IN th:Thai:TH tk:Latn:TM tr:Latn:TR uk:Cyrl:UA ur:Arab:PK uz:Latn:UZ vi:Latn:VN zh:Hans:CN zu:Latn:ZA";
  const otherScripts =
    " az-IQ:Arab az-IR:Arab az-RU:Cyrl az-SU:Cyrl kk-AF:Arab kk-CN:Arab kk-IR:Arab kk-MN:Arab ky-CN:Arab ky-TR:Latn mn-CN:Mong ms-CC:Arab pa-PK:Arab sr-ME:Latn sr-RO:Latn sr-TR:Latn uz-AF:Arab uz-CN:Cyrl zh-AU:Hant zh-BN:Hant zh-GB:Hant zh-GF:Hant zh-HK:Hant zh-ID:Hant zh-MO:Hant zh-PA:Hant zh-PF:Hant zh-PH:Hant zh-PZ:Hant zh-SR:Hant zh-TH:Hant zh-TW:Hant zh-UK:Hant zh-US:Hant zh-VD:Hant zh-VN:Hant ";

  function likely(language) {
    const found = ` ${likelyLanguages} `.match(new RegExp(` ${language}:(\\w+):(\\w+) `));
    if (!found) throw new RangeError(`Lokma has no likely subtags for "${language}"`);
    return { script: found[1], region: found[2] };
  }

  const scriptOf = (language, region) =>
    otherScripts.match(new RegExp(` ${language}-${region}:(\\w+) `))?.[1] ?? likely(language).script;

  const scriptRegions = {
    __proto__: null,
    "az-Arab": "IR",
    "kk-Arab": "CN",
    "mn-Mong": "CN",
    "pa-Arab": "PK",
    "uz-Arab": "AF",
    "zh-Hant": "TW",
  };
  const has = (list, region) => ` ${list} `.includes(` ${region} `);
  const weeks = [
    [6, [4, 5], "AF"],
    [
      7,
      [6, 7],
      "AG AS BD BR BS BT BW BZ CA CO DM DO ET GT GU HK HN ID IS JM JP KE KH KR LA MH MM MO MT MX MZ NI NP PA PE PH PK PR PT PY SG SV TH TT TW UM US VE VI WS ZA ZW",
    ],
    [6, [5, 6], "BH DZ EG IQ JO KW LY OM QA SD SY"],
    [6, [6, 7], "DJ"],
    [7, [5, 6], "IL SA YE"],
    [7, [7], "IN"],
    [6, [5], "IR"],
    [5, [6, 7], "MV"],
    [1, [7], "UG"],
  ];
  const twelveHours =
    "419 AE AG AL AS AU BB BD BH BM BN BO BS BT CA CO CR CU CY DJ DM DO DZ EC EG EH ER ET FJ FM GD GH GM GR GT GU GY HK HN IN IQ JM JO KH KI KN KP KR KW KY LB LC LR LS LY MH MO MP MR MW MX MY NA NH NI NZ OM PA PE PG PH PK PR PS PW QA SA SB SD SG SL SO SS SV SY SZ TC TD TN TO TT TW UM US VC VE VG VI VU WS YD YE";
  const nativeDigits =
    " ar:arab:Arab as:beng:Beng bho:deva:Deva bn:beng:Beng ccp:cakm:Cakm ckb:arab:Arab dz:tibt:Tibt fa:arabext:Arab ff:adlm:Adlm ks:arabext:Arab mni:beng:Beng mr:deva:Deva my:mymr:Mymr ne:deva:Deva nqo:nkoo:Nkoo pa:arabext:Arab ps:arabext:Arab sa:deva:Deva sat:olck:Olck sd:arab:Arab ur:arabext:Arab uz:arabext:Arab ";

  function usualNumberingSystem({ language, script, region }) {
    const found = nativeDigits.match(new RegExp(` ${language}:(\\w+):(\\w+) `));
    if (!found || (script !== undefined && script !== found[2])) return "latn";
    let isUsual = true;
    if (language === "ar") isUsual = has("BH DJ EG ER IL IQ JO KM KW LB MR OM PS QA SA SD SO SS SY TD YE", region);
    else if (language === "bn" || language === "sd") isUsual = region !== "IN";
    else if (language === "ur") isUsual = region === "IN";
    else if (language === "ff" || language === "pa" || language === "uz")
      isUsual = script !== undefined || has("pa-PK uz-AF", `${language}-${region}`);
    return isUsual ? found[1] : "latn";
  }

  const otherCalendars = "AF IR TH";
  const rightToLeft = ["Adlm", "Arab", "Hebr", "Mand", "Mend", "Nkoo", "Rohg", "Samr", "Syrc", "Thaa", "Yezi"];
  const days = ["mon", "tue", "wed", "thu", "fri", "sat", "sun"];
  const keywordNames = [
    ["calendar", "ca"],
    ["collation", "co"],
    ["firstDayOfWeek", "fw"],
    ["hourCycle", "hc"],
    ["caseFirst", "kf"],
    ["numeric", "kn"],
    ["numberingSystem", "nu"],
  ];
  const keywordType = /^[a-z\d]{3,8}(-[a-z\d]{3,8})*$/i;

  function parseTag(tag) {
    const found = languageTag.exec(tag);
    const extensions = [];
    const keywords = new Map();
    let attributes = [];
    let privateUse = "";
    let rest = found[5] ?? "";
    const private_ = rest.indexOf("-x-");
    if (private_ >= 0) {
      privateUse = rest.slice(private_);
      rest = rest.slice(0, private_);
    }
    for (const extension of rest.split(/-(?=[a-wyz\d]-)/).filter(Boolean)) {
      if (extension[0] !== "u") {
        extensions.push(extension);
        continue;
      }
      let key;
      for (const subtag of extension.slice(2).split("-")) {
        if (subtag.length === 2) keywords.set((key = subtag), []);
        else if (key === undefined) attributes.push(subtag);
        else keywords.get(key).push(subtag);
      }
    }
    return {
      language: found[1],
      script: found[2]?.slice(1),
      region: found[3]?.slice(1),
      variants: found[4] ? found[4].slice(1) : undefined,
      attributes,
      keywords,
      extensions,
      privateUse,
    };
  }

  function writeTag({ language, script, region, variants, attributes, keywords, extensions, privateUse }) {
    let tag = language;
    for (const subtag of [script, region, variants]) if (subtag !== undefined) tag += `-${subtag}`;
    const unicode = [...attributes];
    for (const [key, types] of keywords) unicode.push(key, ...types);
    const all = [...extensions];
    if (unicode.length) all.push(["u", ...unicode].join("-"));
    all.sort();
    for (const extension of all) tag += `-${extension}`;
    return tag + privateUse;
  }

  let tagOf;

  class Locale {
    #tag;
    #fields;

    static {
      tagOf = value => (#tag in value ? value.#tag : undefined);
    }

    constructor(tag, options = undefined) {
      if (typeof tag !== "string" && (tag === null || (typeof tag !== "object" && typeof tag !== "function")))
        throw new TypeError("a locale must be a string or an object");
      const text = typeof tag === "object" && #tag in tag ? tag.#tag : `${tag}`;
      const given = coerceOptions(options);
      const fields = parseTag(getCanonicalLocales([text])[0]);
      const subtag = (name, pattern) => {
        const value = given[name];
        if (value === undefined) return;
        const written = `${value}`;
        if (!pattern.test(written)) throw new RangeError(`invalid ${name} "${written}"`);
        fields[name] = written.toLowerCase();
      };
      subtag("language", /^([a-z]{2,3}|[a-z]{5,8})$/i);
      subtag("script", /^[a-z]{4}$/i);
      subtag("region", /^([a-z]{2}|\d{3})$/i);
      subtag("variants", /^([a-z\d]{5,8}|\d[a-z\d]{3})(-([a-z\d]{5,8}|\d[a-z\d]{3}))*$/i);
      for (const [name, key] of keywordNames) {
        let value;
        if (name === "hourCycle") value = choice(given, name, ["h11", "h12", "h23", "h24"], undefined);
        else if (name === "caseFirst") value = choice(given, name, ["upper", "lower", "false"], undefined);
        else value = given[name];
        if (value === undefined) continue;
        if (name === "numeric") value = String(Boolean(value));
        else {
          value = `${value}`;
          if (name === "firstDayOfWeek") value = /^[0-7]$/.test(value) ? days[(Number(value) + 6) % 7] : value;
          if (!keywordType.test(value)) throw new RangeError(`invalid ${name} "${value}"`);
        }
        fields.keywords.set(key, value === "true" ? [] : value.toLowerCase().split("-"));
      }
      this.#tag = getCanonicalLocales(writeTag(fields))[0];
      this.#fields = parseTag(this.#tag);
    }

    #keyword(key) {
      const types = this.#fields.keywords.get(key);
      return types === undefined ? undefined : types.join("-");
    }

    #with(language, script, region) {
      return new Locale(writeTag({ ...this.#fields, language, script, region }));
    }

    #maximized({ language, script, region } = this.#fields) {
      if (language === "und") throw new RangeError("Lokma has no likely subtags without a language");
      if (script === undefined) script = region === undefined ? likely(language).script : scriptOf(language, region);
      region ??= scriptRegions[`${language}-${script}`] ?? likely(language).region;
      return { language, script, region };
    }

    toString() {
      return this.#tag;
    }

    maximize() {
      const { language, script, region } = this.#maximized();
      return this.#with(language, script, region);
    }

    minimize() {
      const full = this.#maximized();
      const { language, script, region } = full;
      for (const candidate of [{ language }, { language, region }, { language, script }]) {
        const again = this.#maximized(candidate);
        if (again.script === script && again.region === region)
          return this.#with(language, candidate.script, candidate.region);
      }
      return this.#with(language, script, region);
    }

    get baseName() {
      const { language, script, region, variants } = this.#fields;
      return writeTag({
        language,
        script,
        region,
        variants,
        attributes: [],
        keywords: [],
        extensions: [],
        privateUse: "",
      });
    }

    get calendar() {
      return this.#keyword("ca");
    }

    get caseFirst() {
      return this.#keyword("kf");
    }

    get collation() {
      return this.#keyword("co");
    }

    get firstDayOfWeek() {
      return this.#keyword("fw");
    }

    get hourCycle() {
      return this.#keyword("hc");
    }

    get numeric() {
      const value = this.#keyword("kn");
      return value === "" || value === "true";
    }

    get numberingSystem() {
      return this.#keyword("nu");
    }

    get language() {
      return this.#fields.language;
    }

    get script() {
      return this.#fields.script;
    }

    get region() {
      return this.#fields.region;
    }

    get variants() {
      return this.#fields.variants;
    }

    #region() {
      const override = /^([a-z]{2})[a-z\d]{3,4}$/.exec(this.#keyword("rg") ?? "")?.[1].toUpperCase();
      if (override !== undefined && override !== "ZZ" && displayName(`region;${override}`) !== undefined)
        return override;
      return this.#fields.region ?? this.#maximized().region;
    }

    getCalendars() {
      const calendar = this.#keyword("ca");
      if (calendar !== undefined) return [calendar];
      if (has(otherCalendars, this.#region())) throw new RangeError('Lokma has the calendar "gregory" only');
      return ["gregory"];
    }

    getCollations() {
      const collation = this.#keyword("co");
      return collation === undefined ? ["emoji", "eor"] : [collation];
    }

    getHourCycles() {
      const cycle = this.#keyword("hc");
      if (cycle !== undefined) return [cycle];
      const region = this.#region();
      const name = `${this.#fields.language}-${region}`;
      return [name !== "fr-CA" && (has(twelveHours, region) || has("ar-001 en-001", name)) ? "h12" : "h23"];
    }

    getNumberingSystems() {
      const system = this.#keyword("nu");
      if (system !== undefined) return [system];
      return [usualNumberingSystem(this.#fields)];
    }

    getTimeZones() {
      if (this.#fields.region === undefined) return undefined;
      throw new RangeError("Lokma has no time zones by region");
    }

    getTextInfo() {
      const script = this.#fields.script ?? this.#maximized().script;
      return { direction: rightToLeft.includes(script) ? "rtl" : "ltr" };
    }

    getWeekInfo() {
      const region = this.#region();
      const found = weeks.find(week => has(week[2], region));
      const day = this.#keyword("fw");
      const firstDay = day === undefined || !days.includes(day) ? (found?.[0] ?? 1) : days.indexOf(day) + 1;
      return { firstDay, weekend: found ? [...found[1]] : [6, 7] };
    }
  }
  add(Locale, "Locale", false);

  const durationUnits = [
    ["years", "year", "year", "years", "yr", "yrs", "y"],
    ["months", "month", "month", "months", "mth", "mths", "m"],
    ["weeks", "week", "week", "weeks", "wk", "wks", "w"],
    ["days", "day", "day", "days", "day", "days", "d"],
    ["hours", "hour", "hour", "hours", "hr", "hr", "h"],
    ["minutes", "minute", "minute", "minutes", "min", "min", "m"],
    ["seconds", "second", "second", "seconds", "sec", "sec", "s"],
    ["milliseconds", "millisecond", "millisecond", "milliseconds", "ms", "ms", "ms"],
    ["microseconds", "microsecond", "microsecond", "microseconds", "μs", "μs", "μs"],
    ["nanoseconds", "nanosecond", "nanosecond", "nanoseconds", "ns", "ns", "ns"],
  ];

  function durationOptions(given, baseStyle) {
    const result = [];
    let previous = "";
    for (let i = 0; i < durationUnits.length; i++) {
      const name = durationUnits[i][0];
      const isClock = i >= 4 && i <= 6;
      const isFraction = i >= 7;
      const allowed = isClock ? [...styles, "numeric", "2-digit"] : isFraction ? [...styles, "numeric"] : styles;
      let style = choice(given, name, allowed, undefined);
      let displayDefault = "always";
      if (style === undefined) {
        const follows = previous === "numeric" || previous === "2-digit" || previous === "fractional";
        if (baseStyle === "digital") {
          if (i < 4 || i > 6) displayDefault = "auto";
          style = isClock ? "numeric" : isFraction ? "numeric" : "short";
        } else if (follows) {
          if (i !== 5 && i !== 6) displayDefault = "auto";
          style = "numeric";
        } else {
          displayDefault = "auto";
          style = baseStyle;
        }
      }
      if (style === "numeric" && isFraction) style = "fractional";
      const display = choice(given, `${name}Display`, ["auto", "always"], displayDefault);
      if (previous === "fractional" && style !== "fractional")
        throw new RangeError(`${name} must be part of the fraction`);
      if (previous === "numeric" || previous === "2-digit") {
        if (style !== "fractional" && style !== "numeric" && style !== "2-digit")
          throw new RangeError(`${name} must be numeric after a numeric unit`);
        if (i === 5 || i === 6) style = "2-digit";
      }
      result.push({ style, display });
      previous = style;
    }
    return result;
  }

  function durationRecord(duration) {
    if ((typeof duration !== "object" && typeof duration !== "function") || duration === null) {
      if (typeof duration === "string") throw new RangeError("Lokma does not read durations from text");
      throw new TypeError("a duration must be an object");
    }
    const values = [];
    let isThere = false;
    let isMixed = false;
    let sign = 0;
    for (const name of durationUnits.map(unit => unit[0]).sort()) {
      const value = duration[name];
      let number = 0;
      if (value !== undefined) {
        isThere = true;
        number = +value;
        if (!Number.isInteger(number)) throw new RangeError(`${name} must be a whole number`);
        if (number !== 0) {
          isMixed ||= sign !== 0 && Math.sign(number) !== sign;
          sign = Math.sign(number);
        }
      }
      values[durationUnits.findIndex(unit => unit[0] === name)] = number + 0;
    }
    if (!isThere) throw new TypeError("a duration needs a unit");
    if (isMixed) throw new RangeError("the units of a duration must have one sign");
    for (let i = 0; i < 3; i++)
      if (Math.abs(values[i]) >= 2 ** 32) throw new RangeError(`${durationUnits[i][0]} is out of range`);
    const [days, hours, minutes, seconds, milli, micro, nano] = values.slice(3).map(value => BigInt(value));
    const total =
      (((days * 24n + hours) * 60n + minutes) * 60n + seconds) * 1000000000n + milli * 1000000n + micro * 1000n + nano;
    if ((total < 0n ? -total : total) >= 2n ** 53n * 1000000000n) throw new RangeError("the duration is out of range");
    return { values, isNegative: sign < 0 };
  }

  function durationFraction(values, index) {
    let total = 0n;
    for (let i = index; i <= 9; i++) total = total * 1000n + BigInt(values[i]);
    if (total < 0n) total = -total;
    const places = (9 - index) * 3;
    const text = total.toString().padStart(places + 1, "0");
    return `${text.slice(0, text.length - places)}.${text.slice(text.length - places)}`;
  }

  class DurationFormat {
    #locale;
    #style;
    #units;
    #fractionalDigits;

    constructor(locales = undefined, options = undefined) {
      const locale = resolveLocale(locales);
      const given = objectOptions(options);
      readMatcher(given);
      new NumberFormat("en-US", { __proto__: null, numberingSystem: readNumberingSystem(given) });
      this.#style = choice(given, "style", [...styles, "digital"], "short");
      this.#units = durationOptions(given, this.#style);
      let digits = given.fractionalDigits;
      if (digits !== undefined) {
        digits = +digits;
        if (!(digits >= 0 && digits <= 9)) throw new RangeError("fractionalDigits is out of range");
        digits = Math.floor(digits);
      }
      this.#fractionalDigits = digits;
      this.#locale = locale;
    }

    #parts(duration) {
      const units = this.#units;
      const { values, isNegative } = durationRecord(duration);
      const groups = [];
      let isSignWritten = false;
      let clock;
      for (let i = 0; i < 10; i++) {
        const [, singular, long, longs, short, shorts, narrow] = durationUnits[i];
        const { style, display } = units[i];
        const isNumeric = style === "numeric" || style === "2-digit";
        const absorbs = i >= 6 && i < 9 && units[i + 1].style === "fractional";
        let value = absorbs ? durationFraction(values, i) : Math.abs(values[i]);
        const isZero = Number(value) === 0;
        let isShown = !isZero || display === "always";
        if (i === 5 && clock !== undefined) {
          const later = values.slice(6).some(part => part !== 0);
          isShown ||= later || units[6].display === "always";
        }
        if (isShown) {
          const format = { __proto__: null };
          if (style === "2-digit") format.minimumIntegerDigits = 2;
          if (isNumeric) format.useGrouping = false;
          if (absorbs) {
            format.minimumFractionDigits = this.#fractionalDigits ?? 0;
            format.maximumFractionDigits = this.#fractionalDigits ?? 9;
            format.roundingMode = "trunc";
          }
          if (!isSignWritten && isNegative) {
            value = typeof value === "string" ? `-${value}` : -value;
          } else if (isSignWritten) format.signDisplay = "never";
          isSignWritten = true;
          const parts = apply(formatToParts, new NumberFormat("en-US", format), [value]);
          for (const part of parts) part.unit = singular;
          if (isNumeric) {
            if (clock === undefined) groups.push((clock = parts));
            else clock.push({ type: "literal", value: ":" }, ...parts);
          } else {
            const digits = parts.filter(part => part.type !== "minusSign");
            const isOne = digits.length === 1 && digits[0].value === "1";
            const label =
              style === "long" ? (isOne ? long : longs) : style === "short" ? (isOne ? short : shorts) : narrow;
            if (style !== "narrow") parts.push({ type: "literal", value: " ", unit: singular });
            parts.push({ type: "unit", value: label, unit: singular });
            groups.push(parts);
          }
        }
        if (absorbs) break;
      }
      const style = this.#style === "digital" ? "short" : this.#style;
      const [pair, middle, end] = listPatterns.unit[style];
      const result = [];
      for (let i = 0; i < groups.length; i++) {
        if (i > 0)
          result.push({ type: "literal", value: groups.length === 2 ? pair : i === groups.length - 1 ? end : middle });
        result.push(...groups[i]);
      }
      return result;
    }

    format(duration) {
      return joinParts(this.#parts(duration));
    }

    formatToParts(duration) {
      return this.#parts(duration);
    }

    resolvedOptions() {
      const result = { locale: this.#locale, numberingSystem: "latn", style: this.#style };
      for (let i = 0; i < 10; i++) {
        const name = durationUnits[i][0];
        const { style, display } = this.#units[i];
        result[name] = style === "fractional" ? "numeric" : style;
        result[`${name}Display`] = display;
      }
      if (this.#fractionalDigits !== undefined) result.fractionalDigits = this.#fractionalDigits;
      return result;
    }
  }
  add(DurationFormat, "DurationFormat", true);

  return value => tagOf(value);
}

export default defineIntl;

const ObjectDefineProperty = Object.defineProperty;
const ObjectGetOwnPropertyNames = Object.getOwnPropertyNames;
const { apply } = Reflect;
const { exec } = RegExp.prototype;

function define(object, name, value) {
  ObjectDefineProperty(object, name, { __proto__: null, value, writable: true, configurable: true });
}

function defineIntl(intl, displayName, brand, ask) {
  const { getCanonicalLocales, NumberFormat } = intl;
  const supported = NumberFormat.supportedLocalesOf;
  const { formatToParts, resolvedOptions } = NumberFormat.prototype;
  const formatOf = Object.getOwnPropertyDescriptor(NumberFormat.prototype, "format")!.get!;
  const questions = {
    __proto__: null,
    resolve: 0,
    plural: 1,
    pluralCategories: 2,
    list: 3,
    relative: 4,
    name: 5,
    segment: 6,
    likely: 7,
    preferences: 8,
    timeSeparator: 9,
    replaced: 10,
    relativeFields: 11,
  };
  const englishTag = /^en(-US)?$/;
  const english = key => displayName("en", key);
  const hasEnglish = ask(questions.replaced) === undefined;

  /** Without an `id` the words are the English ones of `displayName`. */
  function resolveLocale(tags, hasNumbering = false, numbering: string | undefined = undefined) {
    const first = tags.length === 0 ? "en-US" : tags[0];
    if (numbering === undefined && hasEnglish && englishTag.test(first)) return { locale: first, id: undefined, numbering: "latn" };
    const answer = ask(
      questions.resolve,
      tags.length === 0 ? "" : `${tags.join("\0")}\0`,
      hasNumbering ? "1" : "",
      numbering ?? "",
    );
    const [id, locale, digits] = answered(answer).split("\0");
    return { locale, id: hasEnglish && englishTag.test(locale) && digits === "latn" ? undefined : id, numbering: digits };
  }

  const answered = answer => {
    if (answer === undefined) throw new TypeError("ICU cannot do this in this locale");
    return answer;
  };
  const splitParts = answer => answered(answer).split("\0").slice(0, -1);
  const twoUnits = (text, at) => text.charCodeAt(at) + text.charCodeAt(at + 1) * 65536;

  /** The list in the language of `id` as parts: the literals of ICU between the elements. */
  function icuListParts(id, type, style, list) {
    const parts: any[] = [];
    if (list.length === 0) return parts;
    const request = [questions.list, id, `${type}`, `${style}`];
    for (let i = 0; i < list.length; i++) request.push(list[i]);
    const answer = answered(apply(ask, undefined, request));
    const count = twoUnits(answer, 0);
    const text = answer.slice(2 + count * 4);
    let end = 0;
    for (let i = 0; i < count; i++) {
      const start = twoUnits(answer, 2 + 4 * i);
      const limit = twoUnits(answer, 4 + 4 * i);
      if (start > end) parts.push({ type: "literal", value: text.slice(end, start) });
      parts.push({ type: "element", value: text.slice(start, limit) });
      end = limit;
    }
    if (end < text.length) parts.push({ type: "literal", value: text.slice(end) });
    return parts;
  }

  function objectOptions(options) {
    if (options === undefined) return { __proto__: null };
    if (options === null || (typeof options !== "object" && typeof options !== "function"))
      throw new TypeError("options argument is not an object or undefined");
    return options;
  }

  function coerceOptions(options) {
    if (options === undefined) return { __proto__: null };
    if (options === null) throw new TypeError("options must not be null");
    return Object(options);
  }

  /** The list of an error as JavaScriptCore writes it, also where it reads oddly. */
  function listed(values) {
    const quoted = values.map(value => `"${value}"`);
    if (values.length === 2) return quoted.join(" or ");
    const last = quoted.pop();
    if (last === '"2-digit"') quoted.push(`${quoted.splice(-2).join(" or ")}`);
    return `${quoted.join(", ")}, or ${last}`;
  }

  function choice(options, name, values, fallback, said = `${name} must be either`) {
    const value = options[name];
    if (value === undefined) return fallback;
    const text = `${value}`;
    if (!values.includes(text)) throw new RangeError(`${said} ${listed(values)}`);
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

  const roundingModes = {
    __proto__: null,
    ceil: "ceiling",
    floor: "floor",
    expand: "up",
    trunc: "down",
    halfCeil: "half-ceiling",
    halfFloor: "half-floor",
    halfExpand: "half-up",
    halfTrunc: "half-down",
    halfEven: "half-even",
  };

  /** The digit options of a resolved number format as a skeleton of ICU. */
  function skeletonOf(digits) {
    const places = (minimum, maximum, sign) => sign.repeat(minimum) + "#".repeat(maximum - minimum);
    const { minimumFractionDigits, maximumFractionDigits, minimumSignificantDigits, maximumSignificantDigits } = digits;
    const fraction = () => `.${places(minimumFractionDigits, maximumFractionDigits, "0")}`;
    const significant = () => places(minimumSignificantDigits, maximumSignificantDigits, "@");
    let precision;
    if (digits.roundingIncrement > 1) {
      const text = `${digits.roundingIncrement}`.padStart(maximumFractionDigits + 1, "0");
      const at = text.length - maximumFractionDigits;
      precision = `precision-increment/${text.slice(0, at)}.${text.slice(at)}`;
    } else if (minimumSignificantDigits === undefined) precision = fraction();
    else if (minimumFractionDigits === undefined) precision = significant();
    else precision = `${fraction()}/${significant()}${digits.roundingPriority === "morePrecision" ? "r" : "s"}`;
    if (digits.trailingZeroDisplay === "stripIfInteger") precision += "/w";
    const tokens = [
      `integer-width/*${"0".repeat(digits.minimumIntegerDigits)}`,
      precision,
      `rounding-mode-${roundingModes[digits.roundingMode] ?? "half-up"}`,
      "group-off",
    ];
    if (digits.notation === "compact") tokens.push(`compact-${digits.compactDisplay ?? "short"}`);
    else if (digits.notation !== "standard") tokens.push(digits.notation);
    return tokens.join(" ");
  }

  const exactText = value => (Object.is(value, -0) ? "-0" : `${value}`);
  const decimalText = /^[+-]?(\d+(\.\d*)?|\.\d+)([eE][+-]?\d+)?$/;

  function toPrimitiveNumber(value) {
    if (value === null || (typeof value !== "object" && typeof value !== "function")) return value;
    const convert = value[Symbol.toPrimitive];
    const methods = convert === undefined || convert === null ? [value.valueOf, value.toString] : [convert];
    for (const method of methods) {
      if (typeof method !== "function") continue;
      const result = apply(method, value, ["number"]);
      if (result === null || (typeof result !== "object" && typeof result !== "function")) return result;
    }
    throw new TypeError("No default value");
  }

  /** `ToIntlMathematicalValue`: the decimal text of a finite value, else the number that is not. */
  function mathematicalValue(value) {
    const primitive = toPrimitiveNumber(value);
    if (typeof primitive === "bigint") return `${primitive}`;
    const number = +primitive;
    if (!Number.isFinite(number)) return number;
    if (typeof primitive === "string" && decimalText.test(primitive.trim())) return primitive.trim();
    return exactText(number);
  }

  const categoryOrder = ["zero", "one", "two", "few", "many", "other"];
  const orderedCategories = found =>
    categoryOrder.filter(category => found.includes(category)).map(category => ({ category, pattern: undefined }));

  class PluralRules {
    #locale;
    #id;
    #type;
    #numbers;
    #rules;
    #skeleton;

    constructor(locales = undefined, options = undefined) {
      const requested = getCanonicalLocales(locales);
      const given = coerceOptions(options);
      readMatcher(given);
      const type = choice(given, "type", ["cardinal", "ordinal"], "cardinal", "type must be");
      const notation = choice(given, "notation", ["standard", "scientific", "engineering", "compact"], "standard");
      const compactDisplay = choice(given, "compactDisplay", ["short", "long"], "short");
      const passed = { __proto__: null, useGrouping: false, notation, compactDisplay };
      for (const name of digitOptions.concat(roundingOptions))
        ObjectDefineProperty(passed, name, { __proto__: null, get: () => given[name] });
      const { locale, id } = resolveLocale(requested);
      this.#locale = locale;
      this.#id = id;
      this.#type = type;
      this.#numbers = new NumberFormat("en-US", passed);
      this.#rules =
        id !== undefined
          ? orderedCategories(splitParts(ask(questions.pluralCategories, id, type)))
          : english(`plural/${type}`)
              .split("|")
              .map(category => {
                const rule = english(`plural/${type}/${category}`);
                return { category, pattern: rule === undefined ? undefined : new RegExp(rule) };
              });
    }

    #ask(...values) {
      this.#skeleton ??= skeletonOf(apply(resolvedOptions, this.#numbers, []));
      return answered(ask(questions.plural, this.#id, this.#type, this.#skeleton, ...values));
    }

    #category(value) {
      if (typeof value !== "string") return "other";
      if (this.#id !== undefined) return this.#ask(value);
      let text = apply(formatOf, this.#numbers, [])(Number(value));
      if (text[0] === "-") text = text.slice(1);
      if (this.#type === "ordinal" && text.includes("E")) text = `${Number(text)}`;
      for (const { category, pattern } of this.#rules)
        if (pattern !== undefined && apply(exec, pattern, [text]) !== null) return category;
      return "other";
    }

    select(value) {
      this.#type;
      return this.#category(mathematicalValue(value));
    }

    selectRange(start, end) {
      this.#numbers;
      if (start === undefined || end === undefined) throw new TypeError("start or end is undefined");
      const first = mathematicalValue(start);
      const last = mathematicalValue(end);
      if (first !== first || last !== last) throw new RangeError("Passed numbers are out of range");
      if (this.#id === undefined) return "other";
      return this.#ask(exactText(first), exactText(last));
    }

    resolvedOptions() {
      const type = this.#type;
      const digits: any = apply(resolvedOptions, this.#numbers, []);
      const result: any = { locale: this.#locale, type, notation: digits.notation };
      if (digits.compactDisplay !== undefined) result.compactDisplay = digits.compactDisplay;
      for (const name of digitOptions) if (digits[name] !== undefined) result[name] = digits[name];
      result.pluralCategories = this.#rules.map(rule => rule.category);
      for (const name of roundingOptions) result[name] = digits[name];
      return result;
    }
  }
  add(PluralRules, "PluralRules", true);

  function stringList(list) {
    const strings: string[] = [];
    if (list === undefined) return strings;
    for (const item of list) {
      if (typeof item !== "string") throw new TypeError("Iterable passed to ListFormat includes non String");
      strings.push(item);
    }
    return strings;
  }

  function listParts(list, [pair, middle, end]) {
    const parts: any[] = [];
    for (let i = 0; i < list.length; i++) {
      if (i > 0)
        parts.push({ type: "literal", value: list.length === 2 ? pair : i === list.length - 1 ? end : middle });
      parts.push({ type: "element", value: list[i] });
    }
    return parts;
  }

  const numberFields = { __proto__: null, 0: "integer", 1: "fraction", 2: "decimal", 6: "group" };
  const wholeNumber = 0xffffffff;

  /** A relative time as parts, from where the fields of its number are. */
  function fieldParts(text, found, unit) {
    const value = at => found.charCodeAt(at) + found.charCodeAt(at + 1) * 65536;
    const parts: any[] = [];
    let last = -1;
    for (let at = 0; at < text.length; at++) {
      let field = -1;
      let width = Infinity;
      for (let i = 0; i < found.length; i += 6) {
        const start = value(i);
        const limit = value(i + 2);
        const span = value(i + 4) === wholeNumber ? limit - start + 0.5 : limit - start;
        if (at >= start && at < limit && span < width) {
          field = i;
          width = span;
        }
      }
      if (field === last && parts.length > 0) {
        parts[parts.length - 1].value += text[at];
        continue;
      }
      last = field;
      if (field < 0) parts.push({ type: "literal", value: text[at] });
      else parts.push({ type: numberFields[value(field + 4)] ?? "literal", value: text[at], unit });
    }
    return parts;
  }

  const numberingSystemType = /^[a-z\d]{3,8}(-[a-z\d]{3,8})*$/i;

  function readNumberingSystem(options) {
    const value = options.numberingSystem;
    if (value === undefined) return undefined;
    const text = `${value}`;
    if (!numberingSystemType.test(text)) throw new RangeError("numberingSystem is not a well-formed numbering system value");
    return text;
  }

  const joinParts = parts => parts.map(part => part.value).join("");

  const listTypes = ["conjunction", "disjunction", "unit"];

  class ListFormat {
    #locale;
    #id;
    #type;
    #style;

    constructor(locales = undefined, options = undefined) {
      const requested = getCanonicalLocales(locales);
      const given = objectOptions(options);
      readMatcher(given);
      this.#type = choice(given, "type", listTypes, "conjunction");
      this.#style = choice(given, "style", styles, "long");
      const { locale, id } = resolveLocale(requested);
      this.#locale = locale;
      this.#id = id;
    }

    #parts(list) {
      const id = this.#id;
      if (id !== undefined)
        return icuListParts(id, listTypes.indexOf(this.#type), styles.indexOf(this.#style), stringList(list));
      const pattern = english(`list/${this.#type}/${this.#style}`).split("|");
      return listParts(stringList(list), pattern);
    }

    format(list) {
      return joinParts(this.#parts(list));
    }

    formatToParts(list) {
      return this.#parts(list);
    }

    resolvedOptions() {
      return { locale: this.#locale, type: this.#type, style: this.#style };
    }
  }
  add(ListFormat, "ListFormat", true);

  const timeUnits = ["second", "minute", "hour", "day", "week", "month", "quarter", "year"];
  class RelativeTimeFormat {
    #locale;
    #id;
    #style;
    #numeric;
    #numbers;
    #numberingSystem;

    constructor(locales = undefined, options = undefined) {
      const requested = getCanonicalLocales(locales);
      const given = coerceOptions(options);
      readMatcher(given);
      const numberingSystem = readNumberingSystem(given);
      this.#style = choice(given, "style", styles, "long");
      this.#numeric = choice(given, "numeric", ["always", "auto"], "always");
      const { locale, id, numbering } = resolveLocale(requested, true, numberingSystem);
      this.#locale = locale;
      this.#id = id;
      this.#numberingSystem = numbering;
      this.#numbers = new NumberFormat(locale, {
        __proto__: null,
        numberingSystem: id === undefined ? undefined : numbering,
        roundingMode: id === undefined ? undefined : "halfEven",
      });
    }

    #parts(value, unit) {
      const style = this.#style;
      const number = +value;
      const given = `${unit}`;
      const name = given.endsWith("s") ? given.slice(0, -1) : given;
      if (!timeUnits.includes(name)) throw new RangeError("unit argument is not a recognized unit type");
      if (!Number.isFinite(number)) throw new RangeError("number argument must be finite");
      const isPast = number < 0 || Object.is(number, -0);
      const absolute = Math.abs(number);
      const parts: any = apply(formatToParts, this.#numbers, [absolute]);
      if (this.#id !== undefined) {
        const auto = this.#numeric === "auto" ? "1" : "";
        const unitNumber = `${timeUnits.length - 1 - timeUnits.indexOf(name)}`;
        const text = answered(
          ask(questions.relative, this.#id, `${styles.indexOf(style)}`, auto, unitNumber, exactText(number)),
        );
        if (!hasEnglish) {
          const found = answered(
            ask(questions.relativeFields, this.#id, `${styles.indexOf(style)}`, auto, unitNumber, exactText(number)),
          );
          return fieldParts(text, found, name);
        }
        const written = joinParts(parts);
        const at = text.indexOf(written);
        if (at < 0) return [{ type: "literal", value: text }];
        for (const part of parts) part.unit = name;
        if (at > 0) parts.unshift({ type: "literal", value: text.slice(0, at) });
        if (at + written.length < text.length)
          parts.push({ type: "literal", value: text.slice(at + written.length) });
        return parts;
      }
      const isOne = parts.length === 1 && parts[0].value === "1";
      if (this.#numeric === "auto" && parts.length === 1) {
        const rounded = Number(parts[0].value);
        const word = english(`relative/${style}/${name}/${isPast && rounded ? -rounded : rounded}`);
        if (word !== undefined) return [{ type: "literal", value: word }];
      }
      for (const part of parts) part.unit = name;
      const [prefix, suffix] = english(
        `relative/${style}/${name}/${isPast ? "past" : "future"}/${isOne ? "one" : "other"}`,
      ).split("|");
      if (prefix) parts.unshift({ type: "literal", value: prefix });
      if (suffix) parts.push({ type: "literal", value: suffix });
      return parts;
    }

    format(value, unit) {
      return joinParts(this.#parts(value, unit));
    }

    formatToParts(value, unit) {
      return this.#parts(value, unit);
    }

    resolvedOptions() {
      return {
        locale: this.#locale,
        style: this.#style,
        numeric: this.#numeric,
        numberingSystem: this.#numberingSystem,
      };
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

  const nameTypes = ["language", "region", "script", "currency", "calendar", "dateTimeField"];

  const codeErrors = {
    region: "argument is not a region subtag",
    script: "argument is not a script subtag",
    currency: "argument is not a well-formed currency code",
    calendar: "argument is not a calendar code",
  };

  const calendarCodes = { __proto__: null, gregory: "gregorian", ethioaa: "ethiopic-amete-alem" };

  class DisplayNames {
    #locale;
    #id;
    #style;
    #type;
    #fallback;
    #languageDisplay;

    constructor(locales, options) {
      const requested = getCanonicalLocales(locales);
      if (options === undefined) throw new TypeError("type must not be undefined");
      const given = objectOptions(options);
      readMatcher(given);
      this.#style = choice(given, "style", ["narrow", "short", "long"], "long");
      const type = choice(given, "type", nameTypes, undefined);
      if (type === undefined) throw new TypeError("type must not be undefined");
      this.#fallback = choice(given, "fallback", ["code", "none"], "code");
      this.#languageDisplay = choice(given, "languageDisplay", ["dialect", "standard"], "dialect");
      this.#type = type;
      const { locale, id } = resolveLocale(requested);
      this.#locale = locale;
      this.#id = id;
    }

    #name(type, code) {
      const style = this.#style;
      return (style === "long" ? undefined : english(`${style}/${type};${code}`)) ?? english(`${type};${code}`);
    }

    #icuName(code) {
      const dialect = this.#languageDisplay === "dialect" ? "1" : "";
      const type = `${nameTypes.indexOf(this.#type)}`;
      return ask(questions.name, this.#id ?? "0", type, `${styles.indexOf(this.#style)}`, dialect, code);
    }

    #language(code) {
      const found = languageTag.exec(code)!;
      if (found[4]) return undefined;
      const isDialect = this.#languageDisplay === "dialect";
      const base = found[1];
      let script: string | undefined = found[2]?.slice(1);
      let region: string | undefined = found[3]?.slice(1);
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
      const rest: any[] = [];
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
        if (!text.includes("_") && languageTag.test((text = getCanonicalLocales(text)[0])) && !/-u-/i.test(given))
          text = text.replace(/-u-va-posix$/, "-posix");
        const found = languageTag.exec(text);
        if (given.includes("_") || !found || found[5]) throw new RangeError("argument is not a language id");
        if (this.#id === undefined) name = this.#language(text);
        if (this.#id !== undefined || (name === undefined && found[4])) name = this.#icuName(text);
      } else if (type === "dateTimeField") {
        if (!dateTimeFields.includes(text)) throw new RangeError("argument is not a dateTimeField code");
        name = this.#id === undefined ? this.#name(type, text) : this.#icuName(text);
      } else {
        if (!codePatterns[type].test(text)) throw new RangeError(codeErrors[type]);
        if (type === "region" || type === "currency") text = text.toUpperCase();
        else if (type === "script") text = text[0].toUpperCase() + text.slice(1).toLowerCase();
        else text = text.toLowerCase();
        name = this.#id === undefined ? this.#name(type, text) : this.#icuName(text);
      }
      if (name !== undefined || this.#fallback !== "code") return name;
      return type === "calendar" && this.#id !== undefined ? (calendarCodes[text] ?? text) : text;
    }

    resolvedOptions() {
      const result: any = { locale: this.#locale, style: this.#style, type: this.#type, fallback: this.#fallback };
      if (this.#type === "language") result.languageDisplay = this.#languageDisplay;
      return result;
    }
  }
  add(DisplayNames, "DisplayNames", true);

  let graphemePattern;
  let conjunctPattern;

  /**
   * The rules of UAX #29 for Unicode 18 as the stock Bun has them. Besides the pattern of a segment, `conjunctPattern` is a
   * consonant that belongs to the one before it, because a linker is between them.
   */
  function grapheme() {
    if (graphemePattern) return graphemePattern;
    let lv = "";
    for (let code = 0xac00; code <= 0xd7a3; code += 28) lv += String.fromCharCode(code);
    const hangulL = "[\\u1100-\\u115f\\ua960-\\ua97c]";
    const hangulV = "[\\u1160-\\u11a7\\ud7b0-\\ud7c6]";
    const hangulT = "[\\u11a8-\\u11ff\\ud7cb-\\ud7fb]";
    const hangul = `(?:${hangulL}*(?:${hangulV}+|[${lv}]${hangulV}*|[[\\uac00-\\ud7a3]--[${lv}]])${hangulT}*|${hangulL}+|${hangulT}+)`;
    const prepended = "\\u0600-\\u0605\\u06dd\\u070f\\u0890\\u0891\\u08e2\\u0d4e\\u{110bd}\\u{110cd}\\u{111c2}\\u{111c3}\\u{113d1}\\u{1193f}\\u{11941}\\u{11a84}-\\u{11a89}\\u{11d46}\\u{11f02}";
    const control = `[[\\p{Cc}\\p{Cf}\\p{Zl}\\p{Zp}\\u2065\\ufff0-\\ufff8\\u{e0000}-\\u{e0fff}]--[\\u200c\\u200d\\p{Grapheme_Extend}${prepended}]]`;
    const extending =
      "\\p{Grapheme_Extend}\\p{Emoji_Modifier}\\u05c8\\u05c9\\u0b53\\u0b54\\u1ade\\u1adf\\u1aec-\\u1af0\\u{10ecb}-\\u{10ecf}\\u{10ef0}-\\u{10ef9}\\u{11df0}\\u{1d127}\\u{1d128}\\u{1d250}-\\u{1d252}\\u{1d25b}\\u{1d25c}\\u{1d25f}\\u{1d280}\\u{1d281}";
    const extend = `[${extending}]`;
    const mark = `[[${extending}\\p{Mc}\\u200d\\u0e33\\u0eb3]--[\\u102b\\u102c\\u1038\\u1062-\\u1064\\u1067-\\u106d\\u1083\\u1087-\\u108c\\u108f\\u109a-\\u109c\\u1a61\\u1a63\\u1a64\\uaa7b\\uaa7d\\u{11720}\\u{11721}]]`;
    const prepend = `[${prepended}]`;
    const linker = "[\\u094d\\u09cd\\u0acd\\u0b4d\\u0c4d\\u0d4d\\u1039\\u17d2\\u1a60\\u1b44\\u1bab\\ua9c0\\uaaf6\\u{10a3f}\\u{11133}\\u{113d0}\\u{1193e}\\u{11a47}\\u{11a99}\\u{11f42}]";
    const consonant =
      "[\\u0915-\\u0939\\u0958-\\u095f\\u0978-\\u097f\\u0995-\\u09a8\\u09aa-\\u09b0\\u09b2\\u09b6-\\u09b9\\u09dc\\u09dd\\u09df\\u09f0\\u09f1\\u0a95-\\u0aa8\\u0aaa-\\u0ab0\\u0ab2\\u0ab3\\u0ab5-\\u0ab9\\u0af9\\u0b15-\\u0b28\\u0b2a-\\u0b30\\u0b32\\u0b33\\u0b35-\\u0b39\\u0b5c\\u0b5d\\u0b5f\\u0b71\\u0c15-\\u0c28\\u0c2a-\\u0c39\\u0c58-\\u0c5a\\u0d15-\\u0d3a\\u1000-\\u102a\\u103f\\u1050-\\u1055\\u105a-\\u105d\\u1061\\u1065\\u1066\\u106e-\\u1070\\u1075-\\u1081\\u108e\\u1780-\\u17b3\\u1a20-\\u1a54\\u1b0b\\u1b0c\\u1b13-\\u1b33\\u1b45-\\u1b4c\\u1b83-\\u1ba0\\u1bae\\u1baf\\u1bbb-\\u1bbd\\ua989-\\ua98b\\ua98f-\\ua9b2\\ua9e0-\\ua9e4\\ua9e7-\\ua9ef\\ua9fa-\\ua9fe\\uaa60-\\uaa6f\\uaa71-\\uaa73\\uaa7a\\uaa7e\\uaa7f\\uaae0-\\uaaea\\uabc0-\\uabda\\u{10a00}\\u{10a10}-\\u{10a13}\\u{10a15}-\\u{10a17}\\u{10a19}-\\u{10a35}\\u{11103}-\\u{11126}\\u{11144}\\u{11147}\\u{11380}-\\u{11389}\\u{1138b}\\u{1138e}\\u{11390}-\\u{113b5}\\u{11900}-\\u{11906}\\u{11909}\\u{1190c}-\\u{11913}\\u{11915}\\u{11916}\\u{11918}-\\u{1192f}\\u{11a00}\\u{11a0b}-\\u{11a32}\\u{11a50}\\u{11a5c}-\\u{11a83}\\u{11b0a}\\u{11df1}\\u{11f04}-\\u{11f10}\\u{11f12}-\\u{11f33}]";
    const pictographic = `\\p{Extended_Pictographic}(?:${extend}*\\u200d\\p{Extended_Pictographic})*`;
    const flag = "\\p{Regional_Indicator}{1,2}";
    const core = `(?:${hangul}|${flag}|${pictographic}|[^\\r\\n${control}])`;
    graphemePattern = new RegExp(`\\r\\n|${prepend}*${core}${mark}*|${prepend}+|[^]`, "vy");
    conjunctPattern = new RegExp(`(?<=${linker}[[${extending}\\u200d]--\\u200c]*)${consonant}${mark}*`, "vy");
    return graphemePattern;
  }

  function graphemeEnd(text, start) {
    const pattern = grapheme();
    pattern.lastIndex = start;
    apply(exec, pattern, [text]);
    let end = pattern.lastIndex;
    for (;;) {
      conjunctPattern.lastIndex = end;
      if (apply(exec, conjunctPattern, [text]) === null) return end;
      end = conjunctPattern.lastIndex;
    }
  }

  let wordClasses;
  const knownWordClasses: any[] = [];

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

  function segmentData(text, start, end, granularity, isWord: boolean | undefined = undefined) {
    const segment = text.slice(start, end);
    const data: any = { segment, index: start, input: text };
    if (granularity === "word")
      data.isWordLike =
        isWord ?? /[\p{Alphabetic}\p{N}\u066b\u0600-\u0605\u06dd\u0890\u0891\u08e2]/u.test(segment);
    return data;
  }

  const granularities = ["grapheme", "word", "sentence"];
  const needsDictionary =
    /[\p{sc=Thai}\p{sc=Lao}\p{sc=Khmer}\p{sc=Myanmar}\p{sc=Hangul}\p{scx=Han}\p{scx=Hiragana}\p{scx=Katakana}]/u;

  /** All segments at once from ICU, or `null` if the rules above are the ones to follow. */
  function icuSegments(text, granularity, id) {
    if (id === undefined) {
      if (granularity !== "word" || !needsDictionary.test(text)) return null;
      id = "0";
    }
    const answer = ask(questions.segment, id, `${granularities.indexOf(granularity)}`, text);
    if (answer === undefined) return null;
    const ends: number[] = [];
    const words: boolean[] = [];
    for (let at = 0; at < answer.length; at += 3) {
      ends.push(twoUnits(answer, at));
      words.push(answer.charCodeAt(at + 2) === 1);
    }
    return { ends, words };
  }

  function segmentAt(text, granularity, { ends, words }, number) {
    const start = number === 0 ? 0 : ends[number - 1];
    return segmentData(text, start, ends[number], granularity, words[number]);
  }

  let makeSegments;

  class Segments {
    #text;
    #granularity;
    #id;
    #found;
    #boundary = 0;

    static {
      makeSegments = (text, granularity, id) => {
        const segments = new Segments();
        segments.#text = text;
        segments.#granularity = granularity;
        segments.#id = id;
        return segments;
      };
    }

    containing(index) {
      const text = this.#text;
      const granularity = this.#granularity;
      const wanted = Math.trunc(+index) || 0;
      if (wanted < 0 || wanted >= text.length) return undefined;
      const found = (this.#found ??= { segments: icuSegments(text, granularity, this.#id) }).segments;
      if (found !== null) {
        let low = 0;
        let high = found.ends.length - 1;
        while (low < high) {
          const middle = (low + high) >> 1;
          if (found.ends[middle] <= wanted) low = middle + 1;
          else high = middle;
        }
        return segmentAt(text, granularity, found, low);
      }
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
      return makeIterator(this.#text, this.#granularity, this.#id);
    }
  }
  delete (Segments.prototype as any).constructor;

  let makeIterator;

  class SegmentIterator {
    #text;
    #granularity;
    #id;
    #found;
    #number;
    #position;

    static {
      makeIterator = (text, granularity, id) => {
        const iterator = new SegmentIterator();
        iterator.#text = text;
        iterator.#granularity = granularity;
        iterator.#id = id;
        iterator.#number = 0;
        iterator.#position = 0;
        return iterator;
      };
    }

    next() {
      const text = this.#text;
      const start = this.#position;
      if (start >= text.length) return { value: undefined, done: true };
      const found = (this.#found ??= { segments: icuSegments(text, this.#granularity, this.#id) }).segments;
      if (found !== null) {
        const number = this.#number++;
        this.#position = found.ends[number];
        return { value: segmentAt(text, this.#granularity, found, number), done: false };
      }
      const end = segmentEnds[this.#granularity](text, start);
      this.#position = end;
      return { value: segmentData(text, start, end, this.#granularity), done: false };
    }
  }
  delete (SegmentIterator.prototype as any).constructor;
  const arrayIteratorPrototype = Object.getPrototypeOf([][Symbol.iterator]());
  Object.setPrototypeOf(SegmentIterator.prototype, Object.getPrototypeOf(arrayIteratorPrototype));
  ObjectDefineProperty(SegmentIterator.prototype, Symbol.toStringTag, {
    __proto__: null,
    value: "Segmenter String Iterator",
    configurable: true,
  });

  class Segmenter {
    #locale;
    #id;
    #granularity;

    constructor(locales = undefined, options = undefined) {
      const requested = getCanonicalLocales(locales);
      const given = objectOptions(options);
      readMatcher(given);
      this.#granularity = choice(given, "granularity", granularities, "grapheme");
      const { locale, id } = resolveLocale(requested);
      this.#locale = locale;
      this.#id = id;
    }

    segment(string) {
      const granularity = this.#granularity;
      return makeSegments(`${string}`, granularity, this.#id);
    }

    resolvedOptions() {
      return { locale: this.#locale, granularity: this.#granularity };
    }
  }
  add(Segmenter, "Segmenter", true);

  const days = ["mon", "tue", "wed", "thu", "fri", "sat", "sun"];
  const preference = {
    __proto__: null,
    calendars: 0,
    collations: 1,
    hourCycles: 2,
    numberingSystems: 3,
    timeZones: 4,
    textDirection: 5,
    week: 6,
  };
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
    const found = languageTag.exec(tag)!;
    const extensions: string[] = [];
    const keywords = new Map();
    let attributes: string[] = [];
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

  const variantSubtag = /^([a-z\d]{5,8}|\d[a-z\d]{3})$/i;

  class Locale {
    #tag;
    #fields;

    constructor(tag, options = undefined) {
      if (typeof tag !== "string" && (tag === null || (typeof tag !== "object" && typeof tag !== "function")))
        throw new TypeError("First argument to Intl.Locale must be a string or an object");
      const text = typeof tag === "object" && #tag in tag ? tag.#tag : `${tag}`;
      const given = coerceOptions(options);
      const fields = parseTag(getCanonicalLocales([text])[0]);
      const subtag = (name, pattern) => {
        const value = given[name];
        if (value === undefined) return;
        const written = `${value}`;
        if (!pattern.test(written)) throw new RangeError(`${name} is not a well-formed ${name} value`);
        fields[name] = written.toLowerCase();
      };
      subtag("language", /^([a-z]{2,3}|[a-z]{5,8})$/i);
      subtag("script", /^[a-z]{4}$/i);
      subtag("region", /^([a-z]{2}|\d{3})$/i);
      subtag("variants", /^([a-z\d]{5,8}|\d[a-z\d]{3})(-([a-z\d]{5,8}|\d[a-z\d]{3}))*$/i);
      if (given.variants !== undefined) {
        if (fields.keywords.get("va")?.join("-") === "posix") fields.keywords.delete("va");
        if (fields.privateUse.startsWith("-x-lvariant-")) {
          fields.privateUse += `-${fields.variants}`;
          fields.variants = undefined;
        }
      }
      for (const [name, key] of keywordNames) {
        let value;
        if (name === "hourCycle") value = choice(given, name, ["h11", "h12", "h23", "h24"], undefined, "hourCycle must be");
        else if (name === "caseFirst") value = choice(given, name, ["upper", "lower", "false"], undefined);
        else value = given[name];
        if (value === undefined) continue;
        if (name === "numeric") value = String(Boolean(value));
        else {
          value = `${value}`;
          if (name === "firstDayOfWeek") value = /^[0-7]$/.test(value) ? days[(Number(value) + 6) % 7] : value;
          if (!keywordType.test(value)) throw new RangeError(`${name} is not a well-formed ${name === "numberingSystem" ? "numbering system" : name} value`);
        }
        fields.keywords.set(key, value === "true" ? [] : value.toLowerCase().split("-"));
      }
      this.#tag = getCanonicalLocales(writeTag(fields))[0];
      this.#fields = parseTag(this.#tag);
      brand(this, this.#tag);
    }

    #keyword(key) {
      const types = this.#fields.keywords.get(key);
      return types === undefined ? undefined : types.join("-") || "yes";
    }

    #with(language, script, region) {
      return new Locale(writeTag({ ...this.#fields, language, script, region }));
    }

    #isEnglish() {
      const { language, script, region, keywords } = this.#fields;
      return (
        hasEnglish &&
        language === "en" &&
        (script === undefined || script === "Latn") &&
        (region === undefined || region === "US") &&
        !keywords.has("nu") &&
        !keywords.has("rg") &&
        !keywords.has("sd")
      );
    }

    #likely(isMinimized) {
      let { language, script, region } = this.#fields;
      for (const subtag of [script, region]) if (subtag !== undefined) language += `-${subtag}`;
      const found = parseTag(answered(ask(questions.likely, language, isMinimized ? "1" : "")));
      return this.#with(found.language, found.script, found.region);
    }

    #preferences(what, tag = this.#tag) {
      const answer = ask(questions.preferences, tag, `${what}`);
      if (answer === undefined) throw new TypeError("invalid locale");
      return splitParts(answer);
    }

    toString() {
      return this.#tag;
    }

    maximize() {
      if (this.#isEnglish()) return this.#with("en", "Latn", "US");
      return this.#likely(false);
    }

    minimize() {
      if (this.#isEnglish()) return this.#with("en", undefined, undefined);
      return this.#likely(true);
    }

    get baseName() {
      const { language, script, region, variants, keywords, privateUse } = this.#fields;
      const tag = writeTag({
        language,
        script,
        region,
        variants,
        attributes: [],
        keywords: [],
        extensions: [],
        privateUse: "",
      });
      const posix = keywords.get("va")?.join("-") === "posix" ? "-u-va-posix" : "";
      return tag + posix + (privateUse.startsWith("-x-lvariant-") ? privateUse : "");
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
      return value === "yes" || value === "true";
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
      let found: string | undefined;
      for (const subtag of this.baseName.split("-").slice(1))
        if (apply(exec, variantSubtag, [subtag]) !== null) found = found === undefined ? subtag : `${found}-${subtag}`;
      return found;
    }

    getCalendars() {
      const calendar = this.#keyword("ca");
      if (calendar !== undefined) return [calendar];
      return this.#isEnglish() ? ["gregory"] : this.#preferences(preference.calendars);
    }

    getCollations() {
      const collation = this.#keyword("co");
      if (collation !== undefined) return [collation];
      return this.#isEnglish() ? ["emoji", "eor"] : this.#preferences(preference.collations);
    }

    getHourCycles() {
      const cycle = this.#keyword("hc");
      if (cycle !== undefined) return [cycle];
      return this.#isEnglish() ? ["h12"] : this.#preferences(preference.hourCycles);
    }

    getNumberingSystems() {
      const system = this.#keyword("nu");
      if (system !== undefined) return [system];
      return this.#isEnglish() ? ["latn"] : this.#preferences(preference.numberingSystems);
    }

    getTimeZones() {
      if (this.#fields.region === undefined) return undefined;
      return this.#preferences(preference.timeZones, `und-${this.#fields.region}`);
    }

    getTextInfo() {
      const direction = this.#isEnglish() ? "ltr" : this.#preferences(preference.textDirection)[0];
      return { direction };
    }

    getWeekInfo() {
      const [first, ...weekend] = this.#isEnglish()
        ? [7, 6, 7]
        : this.#preferences(preference.week).map(day => Number(day));
      const day = this.#keyword("fw");
      return { firstDay: day === undefined || !days.includes(day) ? first : days.indexOf(day) + 1, weekend };
    }
  }
  add(Locale, "Locale", false);

  const durationUnits = "years months weeks days hours minutes seconds milliseconds microseconds nanoseconds".split(" ");

  function durationOptions(given, baseStyle) {
    const result: any[] = [];
    let previous = "";
    for (let i = 0; i < durationUnits.length; i++) {
      const name = durationUnits[i];
      const isClock = i >= 4 && i <= 6;
      const isFraction = i >= 7;
      const allowed = isClock ? [...styles, "numeric", "2-digit"] : isFraction ? [...styles, "numeric"] : styles;
      let style = choice(given, name, allowed, undefined, "style must be either");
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
      const display = choice(given, `${name}Display`, ["auto", "always"], displayDefault, "display name must be either");
      if (previous === "fractional" && style !== "fractional")
        throw new RangeError("style option is inconsistent");
      if (previous === "numeric" || previous === "2-digit") {
        if (style !== "fractional" && style !== "numeric" && style !== "2-digit")
          throw new RangeError("style option is inconsistent");
        if (i === 5 || i === 6) style = "2-digit";
      }
      result.push({ style, display });
      previous = style;
    }
    return result;
  }

  const durationText =
    /^([+-])?p(?:(\d+)y)?(?:(\d+)m)?(?:(\d+)w)?(?:(\d+)d)?(t(?:(\d+)(?:[.,](\d{1,9}))?h)?(?:(\d+)(?:[.,](\d{1,9}))?m)?(?:(\d+)(?:[.,](\d{1,9}))?s)?)?$/i;

  /** An ISO 8601 duration as an object of units. A fraction, which only the last part may have, goes down to nanoseconds. */
  function parseDuration(text) {
    const found = durationText.exec(text);
    const [, sign, years, months, weeks, days, time, hours, hourPart, minutes, minutePart, seconds, secondPart] =
      found ?? [];
    const isEmpty = [years, months, weeks, days, hours, minutes, seconds].every(part => part === undefined);
    const hasLater = minutes !== undefined || seconds !== undefined;
    if (
      !found ||
      isEmpty ||
      time?.length === 1 ||
      (hourPart !== undefined && hasLater) ||
      (minutePart !== undefined && seconds !== undefined)
    )
      throw new RangeError(`'${text}' is not a valid Duration string`);
    const factor = sign === "-" ? -1 : 1;
    const whole = part => factor * Number(part ?? 0);
    const result: any = {
      __proto__: null,
      years: whole(years),
      months: whole(months),
      weeks: whole(weeks),
      days: whole(days),
      hours: whole(hours),
      minutes: whole(minutes),
      seconds: whole(seconds),
    };
    const [fraction, unit] =
      hourPart !== undefined ? [hourPart, 3600n] : minutePart !== undefined ? [minutePart, 60n] : [secondPart, 1n];
    let rest = BigInt((fraction ?? "").padEnd(9, "0")) * unit;
    const take = size => {
      const count = rest / size;
      rest %= size;
      return factor * Number(count);
    };
    result.minutes += take(60000000000n);
    result.seconds += take(1000000000n);
    result.milliseconds = take(1000000n);
    result.microseconds = take(1000n);
    result.nanoseconds = take(1n);
    return result;
  }

  function durationRecord(duration) {
    if (typeof duration === "string") duration = parseDuration(duration);
    if ((typeof duration !== "object" && typeof duration !== "function") || duration === null)
      throw new TypeError("Intl.DurationFormat.prototype.format argument needs to be an object or a string");
    const values: any[] = [];
    let isThere = false;
    let isMixed = false;
    let sign = 0;
    for (const name of durationUnits.toSorted()) {
      const value = duration[name];
      let number = 0;
      if (value !== undefined) {
        isThere = true;
        number = +value;
        if (!Number.isInteger(number)) throw new RangeError("Temporal.Duration properties must be integers");
        if (number !== 0) {
          isMixed ||= sign !== 0 && Math.sign(number) !== sign;
          sign = Math.sign(number);
        }
      }
      values[durationUnits.indexOf(name)] = number + 0;
    }
    if (!isThere) throw new TypeError("Object must contain at least one Temporal.Duration property");
    if (isMixed) throw new RangeError("Temporal.Duration properties must be finite and of consistent sign");
    for (let i = 0; i < 3; i++)
      if (Math.abs(values[i]) >= 2 ** 32) throw new RangeError("Temporal.Duration properties must be finite and of consistent sign");
    const [days, hours, minutes, seconds, milli, micro, nano] = values.slice(3).map(value => BigInt(value));
    const total =
      (((days * 24n + hours) * 60n + minutes) * 60n + seconds) * 1000000000n + milli * 1000000n + micro * 1000n + nano;
    if ((total < 0n ? -total : total) >= 2n ** 53n * 1000000000n) throw new RangeError("Temporal.Duration properties must be finite and of consistent sign");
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
    #id;
    #numberingSystem;
    #style;
    #units;
    #fractionalDigits;

    constructor(locales = undefined, options = undefined) {
      const requested = getCanonicalLocales(locales);
      const given = objectOptions(options);
      readMatcher(given);
      const numberingSystem = readNumberingSystem(given);
      new NumberFormat("en-US", { __proto__: null, numberingSystem });
      this.#style = choice(given, "style", [...styles, "digital"], "short");
      this.#units = durationOptions(given, this.#style);
      let digits = given.fractionalDigits;
      if (digits !== undefined) {
        digits = +digits;
        if (!(digits >= 0 && digits <= 9)) throw new RangeError("fractionalDigits is out of range");
        digits = Math.floor(digits);
      }
      this.#fractionalDigits = digits;
      const { locale, id, numbering } = resolveLocale(requested, true, numberingSystem);
      this.#locale = locale;
      this.#id = id;
      this.#numberingSystem = numbering;
    }

    #parts(duration) {
      const units = this.#units;
      const { values, isNegative } = durationRecord(duration);
      const id = this.#id;
      let separator;
      const groups: any[] = [];
      let isSignWritten = false;
      let clock;
      for (let i = 0; i < 10; i++) {
        const plural = durationUnits[i];
        const singular = plural.slice(0, -1);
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
          const format: any = { __proto__: null };
          if (id !== undefined) {
            format.numberingSystem = this.#numberingSystem;
            if (!isNumeric) {
              format.style = "unit";
              format.unit = singular;
              format.unitDisplay = style;
            }
          }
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
          const parts: any = apply(formatToParts, new NumberFormat(this.#locale, format), [value]);
          for (const part of parts) part.unit = singular;
          if (isNumeric) {
            if (clock === undefined) groups.push((clock = parts));
            else {
              separator ??= id === undefined ? ":" : (ask(questions.timeSeparator, id) ?? ":");
              clock.push({ type: "literal", value: separator }, ...parts);
            }
          } else if (id !== undefined) {
            groups.push(parts);
          } else {
            const digits = parts.filter(part => part.type !== "minusSign");
            const isOne = digits.length === 1 && digits[0].value === "1";
            const [space, label] = english(`duration/${style}/${plural}/${isOne ? "one" : "other"}`).split("|");
            if (space) parts.push({ type: "literal", value: space, unit: singular });
            parts.push({ type: "unit", value: label, unit: singular });
            groups.push(parts);
          }
        }
        if (absorbs) break;
      }
      const style = this.#style === "digital" ? "short" : this.#style;
      const result: any[] = [];
      if (id !== undefined) {
        const joined = icuListParts(id, listTypes.indexOf("unit"), styles.indexOf(style), groups.map(joinParts));
        let next = 0;
        for (const part of joined) {
          if (part.type === "element") result.push(...groups[next++]);
          else result.push(part);
        }
        return result;
      }
      const [pair, middle, end] = english(`list/unit/${style}`).split("|");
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
      const result: any = { locale: this.#locale, numberingSystem: this.#numberingSystem, style: this.#style };
      for (let i = 0; i < 10; i++) {
        const name = durationUnits[i];
        const { style, display } = this.#units[i];
        result[name] = style === "fractional" ? "numeric" : style;
        result[`${name}Display`] = display;
      }
      if (this.#fractionalDigits !== undefined) result.fractionalDigits = this.#fractionalDigits;
      return result;
    }
  }
  add(DurationFormat, "DurationFormat", true);

  const classes = ObjectGetOwnPropertyNames(intl).filter(name => name[0] < "a");
  for (const name of classes.sort()) {
    const value = intl[name];
    delete intl[name];
    define(intl, name, value);
  }
}

export default defineIntl;

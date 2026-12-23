//! `FormatNumeric` of ECMA-402. The number comes as the text that `ToString` makes of it, so its digits are
//! the shortest ones that give the same double, and all of them for a `BigInt`.

use crate::parts::{Parts, Ranged, Source};
use crate::tables::{self, Key, key};
use std::borrow::Cow;
use std::cmp::Ordering;

pub const STYLE_DECIMAL: u8 = 0;
pub const STYLE_PERCENT: u8 = 1;
pub const STYLE_CURRENCY: u8 = 2;
pub const STYLE_UNIT: u8 = 3;

pub const UNIT_SHORT: u8 = 0;
pub const UNIT_NARROW: u8 = 1;
pub const UNIT_LONG: u8 = 2;

/// The units of ECMA-402, in the order of `intl_format_units` in `intl_format.c`.
pub const UNITS: [&str; 45] = [
    "acre", "bit", "byte", "celsius", "centimeter", "day", "degree", "fahrenheit", "fluid-ounce", "foot", "gallon",
    "gigabit", "gigabyte", "gram", "hectare", "hour", "inch", "kilobit", "kilobyte", "kilogram", "kilometer", "liter",
    "megabit", "megabyte", "meter", "microsecond", "mile", "mile-scandinavian", "milliliter", "millimeter",
    "millisecond", "minute", "month", "nanosecond", "ounce", "percent", "petabyte", "pound", "second", "stone",
    "terabit", "terabyte", "week", "yard", "year",
];

pub const CURRENCY_SYMBOL: u8 = 0;
pub const CURRENCY_NARROW_SYMBOL: u8 = 1;
pub const CURRENCY_CODE: u8 = 2;
pub const CURRENCY_NAME: u8 = 3;

pub const NOTATION_STANDARD: u8 = 0;
pub const NOTATION_SCIENTIFIC: u8 = 1;
pub const NOTATION_ENGINEERING: u8 = 2;
pub const NOTATION_COMPACT: u8 = 3;

pub const GROUPING_NEVER: u8 = 0;
pub const GROUPING_AUTO: u8 = 1;
pub const GROUPING_ALWAYS: u8 = 2;
pub const GROUPING_MIN2: u8 = 3;

pub const SIGN_AUTO: u8 = 0;
pub const SIGN_NEVER: u8 = 1;
pub const SIGN_ALWAYS: u8 = 2;
pub const SIGN_EXCEPT_ZERO: u8 = 3;
pub const SIGN_NEGATIVE: u8 = 4;

pub const ROUND_CEIL: u8 = 0;
pub const ROUND_FLOOR: u8 = 1;
pub const ROUND_EXPAND: u8 = 2;
pub const ROUND_TRUNC: u8 = 3;
pub const ROUND_HALF_CEIL: u8 = 4;
pub const ROUND_HALF_FLOOR: u8 = 5;
pub const ROUND_HALF_EXPAND: u8 = 6;
pub const ROUND_HALF_TRUNC: u8 = 7;
pub const ROUND_HALF_EVEN: u8 = 8;

pub const DIGITS_FRACTION: u8 = 0;
pub const DIGITS_SIGNIFICANT: u8 = 1;
pub const DIGITS_MORE_PRECISION: u8 = 2;
pub const DIGITS_LESS_PRECISION: u8 = 3;

/// What `SetNumberFormatUnitOptions` and `SetNumberFormatDigitOptions` resolve to. `intl_format.c` has the same struct.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct NumberOptions {
    pub style: u8,
    pub currency_display: u8,
    pub accounting: u8,
    pub notation: u8,
    pub compact_long: u8,
    pub grouping: u8,
    pub sign_display: u8,
    pub rounding_mode: u8,
    pub digits: u8,
    pub strip_if_integer: u8,
    pub minimum_integer: u8,
    pub minimum_fraction: u8,
    pub maximum_fraction: u8,
    pub minimum_significant: u8,
    pub maximum_significant: u8,
    pub currency: [u8; 3],
    pub rounding_increment: u16,
    /// A position in the languages of `tables.rs`.
    pub language: u8,
    pub unit_display: u8,
    /// One more than the position in `UNITS`, 0 for none.
    pub unit: u8,
    /// The same for the unit after `-per-`.
    pub per_unit: u8,
}

/// A symbol or a pattern of the language. A pattern has `{s}` for the sign, `{c}` for the currency, `{p}` for the sign of
/// percent and `{n}` for the number.
fn symbol(options: &NumberOptions, key: Key) -> &'static str {
    tables::language(options.language).word(key)
}

/// What stands before the word of a power of a thousand, and the word: the short ones, then the long ones.
const COMPACT: [[Key; 4]; 2] = [
    [
        key("number/compact/short/0"),
        key("number/compact/short/1"),
        key("number/compact/short/2"),
        key("number/compact/short/3"),
    ],
    [
        key("number/compact/long/0"),
        key("number/compact/long/1"),
        key("number/compact/long/2"),
        key("number/compact/long/3"),
    ],
];

/// `0.d1 d2 … × 10^point`. No digit is zero at either end, and zero has none.
#[derive(Clone, Default)]
struct Decimal {
    digits: Vec<u8>,
    point: i64,
}

enum Value {
    NotANumber,
    Infinite,
    Finite(Decimal),
}

impl Decimal {
    fn new(mut digits: Vec<u8>, mut point: i64) -> Self {
        let leading = digits.iter().take_while(|&&digit| digit == 0).count();
        digits.drain(..leading);
        point -= leading as i64;
        while digits.last() == Some(&0) {
            digits.pop();
        }
        if digits.is_empty() {
            point = 0;
        }
        Self { digits, point }
    }

    fn is_zero(&self) -> bool {
        self.digits.is_empty()
    }

    /// The power of ten of the first digit, 0 for zero.
    fn magnitude(&self) -> i64 {
        if self.is_zero() { 0 } else { self.point - 1 }
    }

    fn times_power_of_ten(&self, power: i64) -> Self {
        let mut result = self.clone();
        if !result.is_zero() {
            result.point += power;
        }
        result
    }

    /// To a multiple of `increment × 10^-places`. `negative` is the sign of the number, which `ceil` and `floor` need.
    fn round(&self, places: i64, increment: u32, mode: u8, negative: bool) -> Self {
        let kept = self.point.saturating_add(places);
        let count = self.digits.len() as i64;
        if increment == 1 && kept >= count {
            return self.clone();
        }
        let digit_at = |index: i64| {
            usize::try_from(index)
                .ok()
                .and_then(|index| self.digits.get(index))
                .copied()
                .unwrap_or(0)
        };
        let mut quotient: Vec<u8> = (0..kept.max(0)).map(digit_at).collect();
        let tail_first = digit_at(kept);
        let tail_rest = kept
            .saturating_add(1)
            .max(0)
            .try_into()
            .ok()
            .and_then(|from: usize| self.digits.get(from..))
            .is_some_and(|rest| rest.iter().any(|&digit| digit != 0));
        let is_exact_tail = tail_first == 0 && !tail_rest;
        let increment = u64::from(increment);
        let twice = quotient
            .iter()
            .fold(0u64, |rest, &digit| (rest * 10 + u64::from(digit)) % (2 * increment));
        let remainder = twice % increment;
        let against_half = match increment.checked_sub(remainder * 2) {
            None => Ordering::Greater,
            Some(0) if is_exact_tail => Ordering::Equal,
            Some(0) => Ordering::Greater,
            Some(1) => match tail_first {
                0..=4 => Ordering::Less,
                5 if !tail_rest => Ordering::Equal,
                _ => Ordering::Greater,
            },
            Some(_) => Ordering::Less,
        };
        let is_even = twice < increment;
        let is_up = !(remainder == 0 && is_exact_tail)
            && match mode {
                ROUND_CEIL => !negative,
                ROUND_FLOOR => negative,
                ROUND_EXPAND => true,
                ROUND_TRUNC => false,
                _ => match against_half {
                    Ordering::Less => false,
                    Ordering::Greater => true,
                    Ordering::Equal => match mode {
                        ROUND_HALF_CEIL => !negative,
                        ROUND_HALF_FLOOR => negative,
                        ROUND_HALF_EXPAND => true,
                        ROUND_HALF_TRUNC => false,
                        _ => !is_even,
                    },
                },
            };
        let mut borrow = remainder;
        for digit in quotient.iter_mut().rev() {
            let subtracted = borrow % 10;
            borrow /= 10;
            if u64::from(*digit) < subtracted {
                *digit += 10;
                borrow += 1;
            }
            *digit -= subtracted as u8;
        }
        if is_up {
            let mut carry = increment;
            for digit in quotient.iter_mut().rev() {
                let sum = u64::from(*digit) + carry;
                *digit = (sum % 10) as u8;
                carry = sum / 10;
            }
            while carry > 0 {
                quotient.insert(0, (carry % 10) as u8);
                carry /= 10;
            }
        }
        let point = quotient.len() as i64 - places;
        Self::new(quotient, point)
    }
}

/// A rounded number, with the fraction digits that are printed at least.
struct Rounded {
    value: Decimal,
    minimum_fraction: i64,
}

fn round_to_fraction(value: &Decimal, options: &NumberOptions, negative: bool) -> Rounded {
    Rounded {
        value: value.round(
            i64::from(options.maximum_fraction),
            u32::from(options.rounding_increment),
            options.rounding_mode,
            negative,
        ),
        minimum_fraction: i64::from(options.minimum_fraction),
    }
}

fn round_to_significant(value: &Decimal, options: &NumberOptions, negative: bool) -> Rounded {
    let places = i64::from(options.maximum_significant) - 1 - value.magnitude();
    let rounded = value.round(places, 1, options.rounding_mode, negative);
    let point = if rounded.is_zero() { 1 } else { rounded.point };
    Rounded {
        minimum_fraction: (i64::from(options.minimum_significant) - point).max(0),
        value: rounded,
    }
}

fn round(value: &Decimal, options: &NumberOptions, negative: bool) -> Rounded {
    match options.digits {
        DIGITS_SIGNIFICANT => round_to_significant(value, options, negative),
        DIGITS_MORE_PRECISION | DIGITS_LESS_PRECISION => {
            let significant = round_to_significant(value, options, negative);
            let fraction = round_to_fraction(value, options, negative);
            let significant_magnitude =
                significant.value.magnitude() - i64::from(options.maximum_significant) + 1;
            let is_finer = significant_magnitude <= -i64::from(options.maximum_fraction);
            if is_finer == (options.digits == DIGITS_MORE_PRECISION) {
                significant
            } else {
                fraction
            }
        }
        _ => round_to_fraction(value, options, negative),
    }
}

/// The digits of a rounded number as the language writes them. Returns whether it wrote a fraction.
fn write_digits(out: &mut Parts, rounded: &Rounded, options: &NumberOptions) -> bool {
    let value = &rounded.value;
    let digit = |index: i64| {
        usize::try_from(index)
            .ok()
            .and_then(|index| value.digits.get(index))
            .map_or('0', |&digit| char::from(b'0' + digit))
    };
    let integer = value.point.max(0);
    let width = integer.max(i64::from(options.minimum_integer));
    let is_grouped = match options.grouping {
        GROUPING_NEVER => false,
        GROUPING_MIN2 => width >= 5,
        _ => width >= 4,
    };
    let group = if is_grouped { symbol(options, const { key("number/group") }) } else { "" };
    for position in (0..width).rev() {
        out.extend("integer", digit(integer - 1 - position));
        if is_grouped && position > 0 && position % 3 == 0 {
            out.push("group", group);
        }
    }
    let mut fraction = (value.digits.len() as i64 - value.point).max(rounded.minimum_fraction);
    if options.strip_if_integer != 0 && value.digits.len() as i64 <= value.point.max(0) {
        fraction = 0;
    }
    if fraction > 0 {
        out.push("decimal", symbol(options, const { key("number/decimal") }));
        for place in 0..fraction {
            out.extend("fraction", digit(value.point + place));
        }
    }
    fraction > 0
}

fn exponent_of(notation: u8, magnitude: i64) -> i64 {
    match notation {
        NOTATION_SCIENTIFIC => magnitude,
        NOTATION_ENGINEERING => magnitude.div_euclid(3) * 3,
        NOTATION_COMPACT if magnitude >= 3 => magnitude.min(12) / 3 * 3,
        _ => 0,
    }
}

/// What `write_finite` wrote.
struct Finite {
    is_zero: bool,
    /// Rounded to 1, without an exponent, and without a fraction where the language wants that.
    is_one: bool,
    /// Where the digits and a scientific exponent end.
    digits_end: usize,
    value: Decimal,
    exponent: i64,
}

/// The number without its sign, its symbol of a percentage or its currency. A compact word follows its digits.
fn write_finite(out: &mut Parts, value: &Decimal, options: &NumberOptions, negative: bool) -> Finite {
    let magnitude = value.magnitude();
    let mut exponent = exponent_of(options.notation, magnitude);
    if options.notation != NOTATION_STANDARD {
        let trial = round(&value.times_power_of_ten(-exponent), options, negative);
        if !trial.value.is_zero() && trial.value.magnitude() != magnitude - exponent {
            exponent = exponent_of(options.notation, magnitude + 1);
        }
    }
    let rounded = round(&value.times_power_of_ten(-exponent), options, negative);
    let is_zero = rounded.value.is_zero();
    let has_fraction = write_digits(out, &rounded, options);
    let is_one = exponent == 0
        && (!has_fraction || symbol(options, const { key("number/pluralZeros") }) == "1")
        && rounded.value.digits == [1]
        && rounded.value.point == 1;
    let digits_end = out.text.len();
    match options.notation {
        NOTATION_SCIENTIFIC | NOTATION_ENGINEERING => {
            out.push("exponentSeparator", symbol(options, const { key("number/exponent") }));
            if exponent < 0 {
                out.push("exponentMinusSign", symbol(options, const { key("number/minus") }));
            }
            out.push("exponentInteger", &exponent.unsigned_abs().to_string());
        }
        NOTATION_COMPACT if exponent > 0 => {
            let step = usize::try_from(exponent / 3 - 1).unwrap_or(0).min(3);
            let is_long = options.compact_long != 0
                && (options.style != STYLE_CURRENCY || options.currency_display == CURRENCY_NAME);
            let (space, word) = symbol(options, COMPACT[usize::from(is_long)][step])
                .split_once('|')
                .unwrap_or_default();
            out.push("literal", space);
            out.push("compact", word);
        }
        _ => {}
    }
    let is_compact = options.notation == NOTATION_COMPACT;
    Finite {
        is_zero,
        is_one,
        digits_end: if is_compact { digits_end } else { out.text.len() },
        value: rounded.value,
        exponent,
    }
}

/// The codes of `Intl.supportedValuesOf("currency")`.
pub fn supported_currencies() -> impl Iterator<Item = &'static str> {
    tables::language(0).currencies.lines().iter().filter_map(|line| line.split(';').next())
}

/// The digits that ISO 4217 gives a currency.
pub fn currency_digits(code: [u8; 3]) -> u8 {
    currency(0, code)
        .and_then(|line| line.split(';').nth(1))
        .and_then(|digits| digits.parse().ok())
        .unwrap_or(2)
}

fn currency(language: u8, code: [u8; 3]) -> Option<&'static str> {
    let lines = tables::language(language).currencies.lines();
    lines
        .binary_search_by(|line| line.as_bytes().get(..3).unwrap_or(&[]).cmp(&code))
        .ok()
        .map(|index| lines[index])
}

/// The symbol of the currency, or its name, the singular one if `is_one`, and whether its accounting form is the usual one.
fn currency_text(language: u8, code: [u8; 3], display: u8, is_one: bool) -> (String, bool) {
    let code_text: String = code.iter().map(|&letter| char::from(letter)).collect();
    let Some(line) = currency(language, code) else {
        return (code_text, false);
    };
    let mut fields = line.split(';').skip(2);
    let [symbol, narrow, one, other] = [(); 4].map(|()| fields.next().unwrap_or(""));
    let symbol = if symbol.is_empty() { &code_text } else { symbol };
    let is_plain = fields.next() == Some("plain");
    let text = match display {
        CURRENCY_NAME => if is_one { one } else { other }.to_string(),
        CURRENCY_CODE => code_text.clone(),
        CURRENCY_NARROW_SYMBOL if !narrow.is_empty() => narrow.to_string(),
        _ => symbol.to_string(),
    };
    (text, is_plain)
}

/// What a pattern is filled with.
struct Filling<'a> {
    approximately: &'static str,
    sign: (&'static str, &'static str),
    currency: &'a str,
    percent: (&'static str, &'static str),
    number: &'a Parts,
    /// The text of the pattern is the name of a unit.
    is_unit: bool,
}

/// What a pattern says itself. The name of a unit is a part without the space at its ends.
fn push_text(out: &mut Parts, text: &str, is_unit: bool) {
    if !is_unit {
        return out.push("literal", text);
    }
    let after = text.trim_start();
    let name = after.trim_end();
    out.push("literal", &text[..text.len() - after.len()]);
    out.push("unit", name);
    out.push("literal", &after[name.len()..]);
}

/// A currency that ends in a letter is set apart from the digits that follow it. Gives where the sign and where the
/// number start.
fn fill(out: &mut Parts, pattern: &str, filling: &Filling) -> (usize, usize) {
    let (mut sign_at, mut number_at) = (0, 0);
    let mut rest = pattern;
    while let Some(start) = rest.find('{') {
        push_text(out, &rest[..start], filling.is_unit);
        let token = rest.get(start..start + 3).unwrap_or("");
        rest = rest.get(start + 3..).unwrap_or("");
        match token {
            "{s}" => {
                sign_at = out.text.len();
                out.push("approximatelySign", filling.approximately);
                out.push(filling.sign.0, filling.sign.1);
            }
            "{p}" => out.push(filling.percent.0, filling.percent.1),
            "{n}" => {
                number_at = out.text.len();
                out.append(filling.number);
            }
            "{c}" => {
                out.push("currency", filling.currency);
                if rest.starts_with("{n}")
                    && filling.number.text.starts_with(|first: char| first.is_ascii_digit())
                    && filling
                        .currency
                        .ends_with(|last: char| last.is_alphabetic() || last == '.')
                {
                    out.push("literal", "\u{a0}");
                }
            }
            _ => {}
        }
    }
    push_text(out, rest, filling.is_unit);
    (sign_at, number_at)
}

fn parse(text: &[u8]) -> (bool, Value) {
    let (negative, text) = match text.split_first() {
        Some((b'-', rest)) => (true, rest),
        _ => (false, text),
    };
    match text.first() {
        Some(b'N') => return (false, Value::NotANumber),
        Some(b'I') => return (negative, Value::Infinite),
        _ => {}
    }
    let mut digits = Vec::with_capacity(text.len());
    let mut point = None;
    let mut exponent = 0i64;
    let mut bytes = text.iter();
    for &byte in bytes.by_ref() {
        match byte {
            b'0'..=b'9' => digits.push(byte - b'0'),
            b'.' => point = Some(digits.len() as i64),
            _ => break,
        }
    }
    let mut sign = 1;
    for &byte in bytes {
        match byte {
            b'-' => sign = -1,
            b'0'..=b'9' => exponent = exponent.saturating_mul(10).saturating_add(i64::from(byte - b'0')),
            _ => {}
        }
    }
    let point = point.unwrap_or(digits.len() as i64);
    (
        negative,
        Value::Finite(Decimal::new(digits, point.saturating_add(sign * exponent))),
    )
}

/// `text` is `ToString` of the number, with `-0` for negative zero.
pub fn format_number(options: &NumberOptions, text: &[u8]) -> String {
    write_number(options, text, Parts::text_only(), None, false).parts.into_text()
}

/// What `format_number` writes, in its parts.
pub fn number_parts(options: &NumberOptions, text: &[u8]) -> Parts {
    write_number(options, text, Parts::default(), None, false).parts
}

/// The pattern of the unit, for one or for others.
fn unit_pattern(options: &NumberOptions, is_one: bool) -> Cow<'static, str> {
    let words = &tables::language(options.language).words;
    let width = ["short", "narrow", "long"][usize::from(options.unit_display.min(UNIT_LONG))];
    let unit = |place: u8| UNITS.get(usize::from(place).wrapping_sub(1)).copied().unwrap_or("");
    let chosen = |shapes: &'static str| match shapes.split_once('|') {
        Some((one, others)) => {
            if is_one {
                one
            } else {
                others
            }
        }
        None => shapes,
    };
    let find = |key: String| words.value(key.as_bytes()).map(chosen);
    let name = unit(options.unit);
    if options.per_unit == 0 {
        return Cow::Borrowed(find(format!("unit/{width}/{name}")).unwrap_or("{s}{n}"));
    }
    let per = unit(options.per_unit);
    if let Some(pattern) = find(format!("unit/{width}/{name}-per-{per}")) {
        return Cow::Borrowed(pattern);
    }
    let simple = find(format!("unit/{width}/{name}")).unwrap_or("{s}{n}");
    let template = find(format!("unitPer/{width}/{per}")).unwrap_or("{0}");
    Cow::Owned(template.replacen("{0}", simple, 1))
}

/// Whether the unit is the percentage in its short form, which is written as the style `percent` is.
fn is_percent_unit(options: &NumberOptions) -> bool {
    options.style == STYLE_UNIT
        && options.per_unit == 0
        && options.unit_display != UNIT_LONG
        && UNITS.get(usize::from(options.unit).wrapping_sub(1)) == Some(&"percent")
}

/// What tells two rounded numbers apart, although they may be written the same.
#[derive(PartialEq)]
struct Identity {
    is_negative: bool,
    is_infinite: bool,
    digits: Vec<u8>,
    /// The place of the decimal point and the exponent that was taken out.
    places: (i64, i64),
}

/// A formatted number.
struct Written {
    parts: Parts,
    /// Where the affixes of the pattern around the number stand in the text. What is outside is the name of a unit or
    /// of a currency.
    affixes: (usize, usize),
    /// Where the digits stand, with a scientific exponent.
    core: (usize, usize),
    is_one: bool,
    is_zero_input: bool,
    identity: Identity,
}

impl Written {
    /// The affixes around the digits, without the space that sets a currency apart from them: it follows the digits of
    /// one number, not the pattern.
    fn affix_texts(&self) -> [&str; 2] {
        let text = &self.parts.text;
        [
            text[self.affixes.0..self.core.0].trim_end_matches('\u{a0}'),
            &text[self.core.1..self.affixes.1],
        ]
    }
}

/// `out` is empty. `plural` says which form a name takes, in the place of the number.
fn write_number(
    options: &NumberOptions,
    text: &[u8],
    mut out: Parts,
    plural: Option<bool>,
    is_approximate: bool,
) -> Written {
    let (negative, value) = parse(text);
    let is_zero_input = matches!(&value, Value::Finite(value) if value.is_zero());
    let is_infinite = matches!(value, Value::Infinite);
    let neither = || Finite {
        is_zero: false,
        is_one: false,
        digits_end: 0,
        value: Decimal::default(),
        exponent: 0,
    };
    let mut number = out.empty();
    let Finite {
        is_zero,
        is_one,
        digits_end,
        value: rounded,
        exponent,
    } = match &value {
        Value::NotANumber => {
            number.push("nan", symbol(options, const { key("number/nan") }));
            Finite {
                digits_end: number.text.len(),
                ..neither()
            }
        }
        Value::Infinite => {
            number.push("infinity", symbol(options, const { key("number/infinity") }));
            Finite {
                digits_end: number.text.len(),
                ..neither()
            }
        }
        Value::Finite(value) => {
            let value = if options.style == STYLE_PERCENT {
                value.times_power_of_ten(2)
            } else {
                value.clone()
            };
            write_finite(&mut number, &value, options, negative)
        }
    };
    let is_nan = matches!(value, Value::NotANumber);
    let is_negative = match options.sign_display {
        SIGN_NEVER => false,
        SIGN_EXCEPT_ZERO if is_zero || is_nan => false,
        SIGN_NEGATIVE if is_zero => false,
        _ => negative,
    };
    let is_positive = !negative
        && match options.sign_display {
            SIGN_ALWAYS => true,
            SIGN_EXCEPT_ZERO => !is_zero && !is_nan,
            _ => false,
        };
    let sign = match (is_negative, is_positive) {
        (true, _) => ("minusSign", symbol(options, const { key("number/minus") })),
        (_, true) => ("plusSign", symbol(options, const { key("number/plus") })),
        _ => ("literal", ""),
    };
    let is_compact = options.notation == NOTATION_COMPACT;
    let is_compact_percent = is_compact && is_percent_unit(options);
    let percent = if options.style == STYLE_PERCENT || is_compact_percent {
        let kind = if is_compact { "unit" } else { "percentSign" };
        (kind, symbol(options, const { key("number/percentSign") }))
    } else {
        ("literal", "")
    };
    let mut currency = String::new();
    let identity = Identity {
        is_negative: negative,
        is_infinite,
        places: (rounded.point, exponent),
        digits: rounded.digits,
    };
    let is_one_name = plural.unwrap_or(is_one);
    let unit;
    let mut is_named = false;
    let pattern = match options.style {
        _ if is_compact && (options.style == STYLE_PERCENT || is_compact_percent) => {
            is_named = true;
            symbol(options, const { key("number/compactPercent") })
        }
        STYLE_PERCENT => symbol(options, const { key("number/percent") }),
        STYLE_UNIT => {
            is_named = !is_percent_unit(options);
            unit = unit_pattern(options, is_one_name);
            &unit
        }
        STYLE_CURRENCY => {
            let (text, is_plain) = currency_text(
                options.language,
                options.currency,
                options.currency_display,
                is_one_name,
            );
            currency = text;
            if options.currency_display == CURRENCY_NAME {
                is_named = true;
                symbol(options, const { key("number/currencyName") })
            } else if options.accounting != 0 && is_negative && !is_plain {
                symbol(options, const { key("number/accounting") })
            } else {
                symbol(options, const { key("number/currency") })
            }
        }
        _ => "{s}{n}",
    };
    let approximately = if is_approximate {
        symbol(options, const { key("number/approximately") })
    } else {
        ""
    };
    let written = |parts: Parts, affixes: (usize, usize), number_at: usize| Written {
        affixes,
        core: (number_at, number_at + digits_end),
        parts,
        is_one,
        is_zero_input,
        identity,
    };
    if pattern == "{s}{n}" && sign.1.is_empty() && approximately.is_empty() {
        let length = number.text.len();
        return written(number, (0, length), 0);
    }
    let filling = Filling {
        approximately,
        sign,
        currency: &currency,
        percent,
        number: &number,
        is_unit: options.style == STYLE_UNIT,
    };
    let (sign_at, number_at) = fill(&mut out, pattern, &filling);
    let affixes = if is_named {
        (sign_at, number_at + number.text.len())
    } else {
        (0, out.text.len())
    };
    written(out, affixes, number_at)
}

/// `FormatNumericRange`. Neither text is `NaN`.
pub fn format_range(options: &NumberOptions, start: &[u8], end: &[u8]) -> Ranged {
    let write = |text: &[u8], plural: Option<bool>, is_approximate: bool| {
        write_number(options, text, Parts::default(), plural, is_approximate)
    };
    let mut first = write(start, None, false);
    let mut second = write(end, None, false);
    let mut range = Ranged::default();
    let is_one_value = first.identity == second.identity
        || (first.is_zero_input && second.is_zero_input && first.parts.text == second.parts.text);
    if is_one_value {
        let whole = write(start, None, true).parts;
        range.add(Source::Shared, |out| out.append(&whole));
        return range;
    }
    let takes_end = symbol(options, const { key("number/rangeCategory") }) == "end";
    let plural = Some(takes_end && second.is_one);
    if first.is_one != plural.is_some_and(|is_one| is_one) {
        first = write(start, plural, false);
    }
    if second.is_one != plural.is_some_and(|is_one| is_one) {
        second = write(end, plural, false);
    }
    let [before, after] = first.affix_texts();
    let affix_length = before.chars().count() + after.chars().count();
    let is_collapsed = [before, after] == second.affix_texts() && affix_length > 1;
    let has_exponent = matches!(options.notation, NOTATION_SCIENTIFIC | NOTATION_ENGINEERING)
        && !first.identity.is_infinite;
    let is_spaced = has_exponent || (!is_collapsed && affix_length > 0);
    let dash = symbol(options, const { key("number/range") });
    let separator = if is_spaced {
        Cow::Owned(format!(" {dash} "))
    } else {
        Cow::Borrowed(dash)
    };
    range.add(Source::Shared, |out| out.append_between(&first.parts, (0, first.affixes.0)));
    if is_collapsed {
        range.add(Source::Shared, |out| out.append_between(&first.parts, (first.affixes.0, first.core.0)));
        range.add(Source::Start, |out| out.append_between(&first.parts, first.core));
        range.add(Source::Shared, |out| out.push("literal", &separator));
        range.add(Source::End, |out| out.append_between(&second.parts, second.core));
        range.add(Source::Shared, |out| out.append_between(&first.parts, (first.core.1, first.affixes.1)));
    } else {
        range.add(Source::Start, |out| out.append_between(&first.parts, first.affixes));
        range.add(Source::Shared, |out| out.push("literal", &separator));
        range.add(Source::End, |out| out.append_between(&second.parts, second.affixes));
    }
    range.add(Source::Shared, |out| out.append_between(&first.parts, (first.affixes.1, usize::MAX)));
    range
}

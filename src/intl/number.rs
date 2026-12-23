//! `FormatNumeric` of ECMA-402. The number comes as the text that `ToString` makes of it, so its digits are
//! the shortest ones that give the same double, and all of them for a `BigInt`.

use crate::parts::Parts;
use crate::tables::{self, LANGUAGE_COUNT};
use std::cmp::Ordering;
use std::sync::OnceLock;

pub const STYLE_DECIMAL: u8 = 0;
pub const STYLE_PERCENT: u8 = 1;
pub const STYLE_CURRENCY: u8 = 2;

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
}

/// The symbols and patterns of a language. A pattern has `{s}` for the sign, `{c}` for the currency, `{p}` for the sign of
/// percent and `{n}` for the number.
struct Symbols {
    decimal: &'static str,
    group: &'static str,
    nan: &'static str,
    infinity: &'static str,
    minus: &'static str,
    plus: &'static str,
    percent_sign: &'static str,
    exponent: &'static str,
    percent: &'static str,
    compact_percent: &'static str,
    currency: &'static str,
    accounting: &'static str,
    currency_name: &'static str,
    /// What stands before the word of a power of a thousand, and the word: the short ones, then the long ones.
    compact: [[(&'static str, &'static str); 4]; 2],
}

fn symbols(language: u8) -> &'static Symbols {
    static SYMBOLS: [OnceLock<Symbols>; LANGUAGE_COUNT] = [const { OnceLock::new() }; LANGUAGE_COUNT];
    let index = usize::from(language).min(LANGUAGE_COUNT - 1);
    SYMBOLS[index].get_or_init(|| {
        let table = tables::language(language);
        let word = |key: &str| table.word(&format!("number/{key}"));
        Symbols {
            decimal: word("decimal"),
            group: word("group"),
            nan: word("nan"),
            infinity: word("infinity"),
            minus: word("minus"),
            plus: word("plus"),
            percent_sign: word("percentSign"),
            exponent: word("exponent"),
            percent: word("percent"),
            compact_percent: word("compactPercent"),
            currency: word("currency"),
            accounting: word("accounting"),
            currency_name: word("currencyName"),
            compact: ["short", "long"].map(|width| {
                [0, 1, 2, 3].map(|step| {
                    word(&format!("compact/{width}/{step}"))
                        .split_once('|')
                        .unwrap_or_default()
                })
            }),
        }
    })
}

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
    let symbols = symbols(options.language);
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
    for position in (0..width).rev() {
        out.extend("integer", digit(integer - 1 - position));
        if is_grouped && position > 0 && position % 3 == 0 {
            out.push("group", symbols.group);
        }
    }
    let mut fraction = (value.digits.len() as i64 - value.point).max(rounded.minimum_fraction);
    if options.strip_if_integer != 0 && value.digits.len() as i64 <= value.point.max(0) {
        fraction = 0;
    }
    if fraction > 0 {
        out.push("decimal", symbols.decimal);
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

/// What the sign and the name of a currency go by.
#[derive(Clone, Copy)]
struct Written {
    is_zero: bool,
    /// Rounded to 1, without an exponent and without a fraction.
    is_one: bool,
}

/// The number without its sign, its symbol of a percentage or its currency.
fn write_finite(out: &mut Parts, value: &Decimal, options: &NumberOptions, negative: bool) -> Written {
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
        && !has_fraction
        && rounded.value.digits == [1]
        && rounded.value.point == 1;
    match options.notation {
        NOTATION_SCIENTIFIC | NOTATION_ENGINEERING => {
            let symbols = symbols(options.language);
            out.push("exponentSeparator", symbols.exponent);
            if exponent < 0 {
                out.push("exponentMinusSign", symbols.minus);
            }
            out.push("exponentInteger", &exponent.unsigned_abs().to_string());
        }
        NOTATION_COMPACT if exponent > 0 => {
            let step = usize::try_from(exponent / 3 - 1).unwrap_or(0).min(3);
            let is_long = options.compact_long != 0
                && (options.style != STYLE_CURRENCY || options.currency_display == CURRENCY_NAME);
            let (space, word) = symbols(options.language).compact[usize::from(is_long)][step];
            out.push("literal", space);
            out.push("compact", word);
        }
        _ => {}
    }
    Written { is_zero, is_one }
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
    sign: (&'static str, &'static str),
    currency: &'a str,
    percent: (&'static str, &'static str),
    number: &'a Parts,
}

/// A currency that ends in a letter is set apart from the digits that follow it.
fn fill(out: &mut Parts, pattern: &str, filling: &Filling) {
    let mut rest = pattern;
    while let Some(start) = rest.find('{') {
        out.push("literal", &rest[..start]);
        let token = rest.get(start..start + 3).unwrap_or("");
        rest = rest.get(start + 3..).unwrap_or("");
        match token {
            "{s}" => out.push(filling.sign.0, filling.sign.1),
            "{p}" => out.push(filling.percent.0, filling.percent.1),
            "{n}" => out.append(filling.number),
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
    out.push("literal", rest);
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
    write_number(options, text, Parts::text_only()).into_text()
}

/// What `format_number` writes, in its parts.
pub fn number_parts(options: &NumberOptions, text: &[u8]) -> Parts {
    write_number(options, text, Parts::default())
}

/// `out` is empty.
fn write_number(options: &NumberOptions, text: &[u8], mut out: Parts) -> Parts {
    let symbols = symbols(options.language);
    let (negative, value) = parse(text);
    let neither = Written {
        is_zero: false,
        is_one: false,
    };
    let mut number = out.empty();
    let Written { is_zero, is_one } = match &value {
        Value::NotANumber => {
            number.push("nan", symbols.nan);
            neither
        }
        Value::Infinite => {
            number.push("infinity", symbols.infinity);
            neither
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
        (true, _) => ("minusSign", symbols.minus),
        (_, true) => ("plusSign", symbols.plus),
        _ => ("literal", ""),
    };
    let is_compact = options.notation == NOTATION_COMPACT;
    let percent = (if is_compact { "unit" } else { "percentSign" }, symbols.percent_sign);
    let mut currency = String::new();
    let pattern = match options.style {
        STYLE_PERCENT if is_compact => symbols.compact_percent,
        STYLE_PERCENT => symbols.percent,
        STYLE_CURRENCY => {
            let (text, is_plain) = currency_text(
                options.language,
                options.currency,
                options.currency_display,
                is_one,
            );
            currency = text;
            if options.currency_display == CURRENCY_NAME {
                symbols.currency_name
            } else if options.accounting != 0 && is_negative && !is_plain {
                symbols.accounting
            } else {
                symbols.currency
            }
        }
        _ => "{s}{n}",
    };
    let filling = Filling {
        sign,
        currency: &currency,
        percent,
        number: &number,
    };
    fill(&mut out, pattern, &filling);
    out
}

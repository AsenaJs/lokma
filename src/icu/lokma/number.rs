//! `Intl.NumberFormat`, and `toLocaleString` of numbers.

use super::locale;
use super::recent::Recent;
use super::text::{Field, Formatted, Source};
use super::{Failed, run};
use crate::common::charstr::decimal;
use crate::common::locid::Locale;
use crate::common::memory::{Appendable, try_collect, try_push, try_to_vec};
use crate::common::utypes::{U_UNSUPPORTED_ERROR, UErrorCode};
use crate::i18n::formattedvalue::{ConstrainedFieldPosition, FormattedValue as _};
use crate::i18n::number_decimalquantity::DecimalQuantity;
use crate::i18n::number_decnum::DecNum;
use crate::i18n::number_fluent::{LocalizedNumberFormatter, MacroProps, UFormattedNumberData};
use crate::i18n::number_skeletons;
use crate::i18n::numrange_impl::{LocalizedNumberRangeFormatter, UFormattedNumberRangeData};
use crate::i18n::unicode::uformattedvalue::UFIELD_CATEGORY_NUMBER_RANGE_SPAN;
use crate::i18n::unicode::unum::*;
use bun_intl::number as options;
use bun_intl::number::NumberOptions;
use std::cell::RefCell;
use std::rc::Rc;

/// The skeleton of these options, in which `number_skeletons.rs` reads every token.
pub(super) fn skeleton(options: &NumberOptions) -> Vec<u16> {
    let mut result = Vec::new();
    match options.style {
        options::STYLE_PERCENT => add(&mut result, "percent scale/100"),
        options::STYLE_CURRENCY => {
            start_token(&mut result);
            append(&mut result, b"currency/");
            append(&mut result, &options.currency);
            add(&mut result, match options.currency_display {
                options::CURRENCY_NARROW_SYMBOL => "unit-width-narrow",
                options::CURRENCY_CODE => "unit-width-iso-code",
                options::CURRENCY_NAME => "unit-width-full-name",
                _ => "unit-width-short",
            });
        }
        options::STYLE_UNIT => {
            let name = |unit: u8| {
                usize::from(unit)
                    .checked_sub(1)
                    .and_then(|index| options::UNITS.get(index))
                    .copied()
                    .unwrap_or_default()
            };
            start_token(&mut result);
            append(&mut result, b"unit/");
            append(&mut result, name(options.unit).as_bytes());
            if options.per_unit != 0 {
                append(&mut result, b"-per-");
                append(&mut result, name(options.per_unit).as_bytes());
            }
            add(&mut result, match options.unit_display {
                options::UNIT_NARROW => "unit-width-narrow",
                options::UNIT_LONG => "unit-width-full-name",
                _ => "unit-width-short",
            });
        }
        _ => {}
    }
    add(&mut result, match options.rounding_mode {
        options::ROUND_CEIL => "rounding-mode-ceiling",
        options::ROUND_FLOOR => "rounding-mode-floor",
        options::ROUND_EXPAND => "rounding-mode-up",
        options::ROUND_TRUNC => "rounding-mode-down",
        options::ROUND_HALF_CEIL => "rounding-mode-half-ceiling",
        options::ROUND_HALF_FLOOR => "rounding-mode-half-floor",
        options::ROUND_HALF_TRUNC => "rounding-mode-half-down",
        options::ROUND_HALF_EVEN => "rounding-mode-half-even",
        _ => "rounding-mode-half-up",
    });
    start_token(&mut result);
    append(&mut result, b"integer-width/*");
    repeat(&mut result, b'0', options.minimum_integer.into());
    start_token(&mut result);
    precision(options, &mut result);
    add(&mut result, match (options.notation, options.compact_long) {
        (options::NOTATION_SCIENTIFIC, _) => "scientific",
        (options::NOTATION_ENGINEERING, _) => "engineering",
        (options::NOTATION_COMPACT, 0) => "compact-short",
        (options::NOTATION_COMPACT, _) => "compact-long",
        _ => "",
    });
    add(&mut result, match (options.sign_display, options.accounting != 0) {
        (options::SIGN_NEVER, _) => "sign-never",
        (options::SIGN_ALWAYS, false) => "sign-always",
        (options::SIGN_ALWAYS, true) => "sign-accounting-always",
        (options::SIGN_EXCEPT_ZERO, false) => "sign-except-zero",
        (options::SIGN_EXCEPT_ZERO, true) => "sign-accounting-except-zero",
        (options::SIGN_NEGATIVE, false) => "sign-negative",
        (options::SIGN_NEGATIVE, true) => "sign-accounting-negative",
        (_, false) => "sign-auto",
        (_, true) => "sign-accounting",
    });
    add(&mut result, match options.grouping {
        options::GROUPING_NEVER => "group-off",
        options::GROUPING_ALWAYS => "group-on-aligned",
        options::GROUPING_MIN2 => "group-min2",
        _ => "group-auto",
    });
    result
}

fn add(skeleton: &mut Vec<u16>, token: &str) {
    if !token.is_empty() {
        start_token(skeleton);
        append(skeleton, token.as_bytes());
    }
}

fn append(skeleton: &mut Vec<u16>, text: &[u8]) {
    skeleton.add_each(text.iter().map(|&byte| u16::from(byte)));
}

fn repeat(skeleton: &mut Vec<u16>, letter: u8, count: usize) {
    skeleton.add_each(std::iter::repeat_n(u16::from(letter), count));
}

fn start_token(skeleton: &mut Vec<u16>) {
    if !skeleton.is_empty() {
        append(skeleton, b" ");
    }
}

fn precision(options: &NumberOptions, result: &mut Vec<u16>) {
    let digits = |result: &mut Vec<u16>, minimum: u8, maximum: u8, digit: u8| {
        repeat(result, digit, minimum.into());
        repeat(result, b'#', maximum.saturating_sub(minimum).into());
    };
    let fraction = |result: &mut Vec<u16>| {
        append(result, b".");
        digits(result, options.minimum_fraction, options.maximum_fraction, b'0');
    };
    let significant = |result: &mut Vec<u16>| digits(result, options.minimum_significant, options.maximum_significant, b'@');
    let both = |result: &mut Vec<u16>, priority: &[u8]| {
        fraction(result);
        append(result, b"/");
        significant(result);
        append(result, priority);
    };
    match options.digits {
        options::DIGITS_SIGNIFICANT => significant(result),
        options::DIGITS_MORE_PRECISION => both(result, b"r"),
        options::DIGITS_LESS_PRECISION => both(result, b"s"),
        _ if options.rounding_increment > 1 => {
            let places = usize::from(options.maximum_fraction);
            let increment = decimal(options.rounding_increment.into());
            let zeros = (places + 1).saturating_sub(increment.len());
            let whole = zeros + increment.len() - places;
            let text = || std::iter::repeat_n(b'0', zeros).chain(increment.iter().copied()).map(u16::from);
            append(result, b"precision-increment/");
            result.add_each(text().take(whole));
            append(result, b".");
            result.add_each(text().skip(whole));
        }
        _ => fraction(result),
    }
    if options.strip_if_integer != 0 {
        append(result, b"/w");
    }
}

fn macros(options: &NumberOptions) -> Result<MacroProps, UErrorCode> {
    let skeleton = skeleton(options);
    let locale = locale::entry(options.locale).ok_or(U_UNSUPPORTED_ERROR)?;
    number_skeletons::parse(&skeleton, Locale::new(Some(locale.icu)))
}

/// A number as `ToString` writes it, with `-0` for negative zero. To round to steps, ICU takes other digits of a double than
/// of the decimal that is its shortest text, so it has to know what the text comes from.
#[derive(Clone, Copy)]
pub struct Value<'a> {
    pub text: &'a [u8],
    /// Whether it comes from a Number, and not from a `BigInt` or a String.
    pub is_double: bool,
}

pub(super) fn set(quantity: &mut DecimalQuantity, value: Value<'_>) -> Result<(), UErrorCode> {
    let double = value.is_double || value.text.ends_with(b"NaN") || value.text.ends_with(b"Infinity");
    match std::str::from_utf8(value.text).ok().filter(|_| double).and_then(|text| text.parse().ok()) {
        Some(number) => quantity.set_to_double(number),
        None => return quantity.set_to_dec_num(&DecNum::parse(value.text)?),
    }
    Ok(())
}

/// What a number is, for the types of its parts.
#[derive(Clone, Copy)]
pub(super) struct Kind {
    pub(super) is_nan: bool,
    pub(super) is_infinite: bool,
    pub(super) is_negative: bool,
}

impl Kind {
    pub(super) fn of(text: &[u8]) -> Self {
        Self {
            is_nan: text == b"NaN",
            is_infinite: text.ends_with(b"Infinity"),
            is_negative: text.first() == Some(&b'-'),
        }
    }
}

pub(super) fn part_type(field: i32, kind: Kind, is_unit: bool) -> &'static str {
    match field {
        UNUM_INTEGER_FIELD if kind.is_nan => "nan",
        UNUM_INTEGER_FIELD if kind.is_infinite => "infinity",
        UNUM_INTEGER_FIELD => "integer",
        UNUM_FRACTION_FIELD => "fraction",
        UNUM_DECIMAL_SEPARATOR_FIELD => "decimal",
        UNUM_EXPONENT_SYMBOL_FIELD => "exponentSeparator",
        UNUM_EXPONENT_SIGN_FIELD => "exponentMinusSign",
        UNUM_EXPONENT_FIELD => "exponentInteger",
        UNUM_GROUPING_SEPARATOR_FIELD => "group",
        UNUM_CURRENCY_FIELD => "currency",
        UNUM_PERCENT_FIELD if is_unit => "unit",
        UNUM_PERCENT_FIELD => "percentSign",
        UNUM_SIGN_FIELD if kind.is_negative => "minusSign",
        UNUM_SIGN_FIELD => "plusSign",
        UNUM_MEASURE_UNIT_FIELD => "unit",
        UNUM_COMPACT_FIELD => "compact",
        UNUM_APPROXIMATELY_SIGN_FIELD => "approximatelySign",
        _ => "literal",
    }
}

thread_local! {
    static FORMATS: RefCell<Recent<NumberOptions, LocalizedNumberFormatter>> = const { RefCell::new(Recent::new()) };
    static RANGES: RefCell<Recent<NumberOptions, LocalizedNumberRangeFormatter>> = const { RefCell::new(Recent::new()) };
}

pub(super) fn formatter(options: &NumberOptions) -> Result<Rc<LocalizedNumberFormatter>, UErrorCode> {
    FORMATS.with_borrow_mut(|formats| match formats.get(options) {
        Some(format) => Ok(format),
        None => formats.add(*options, LocalizedNumberFormatter::new(macros(options)?)),
    })
}

pub(super) fn formatted(options: &NumberOptions, value: Value<'_>) -> Result<UFormattedNumberData, UErrorCode> {
    let format = formatter(options)?;
    let mut result = UFormattedNumberData::new();
    set(&mut result.quantity, value)?;
    format.format(&mut result)?;
    Ok(result)
}

/// The fields of a formatted number whose parts have the types of `kind`.
pub(super) fn fields(result: &UFormattedNumberData, kind: Kind, is_unit: bool) -> Vec<Field> {
    let mut fields = Vec::new();
    result.base.get_all_field_positions(|field, start, limit| {
        fields.add(Field {
            kind: part_type(field, kind, is_unit),
            start: start as usize,
            end: limit as usize,
        });
    });
    fields
}

/// `FormatNumeric`, with the parts if `has_parts`.
pub fn format(options: &NumberOptions, value: Value<'_>, has_parts: bool) -> Result<Formatted, Failed> {
    run(|| {
        let result = formatted(options, value)?;
        let units = try_to_vec(result.text())?;
        if !has_parts {
            return Formatted::text_only(units);
        }
        let fields = fields(&result, Kind::of(value.text), options.style == options::STYLE_UNIT);
        Formatted::new(units, fields, &[])
    })
}

/// `FormatNumericRange`, with the parts if `has_parts`.
pub fn range(options: &NumberOptions, start: Value<'_>, end: Value<'_>, has_parts: bool) -> Result<Formatted, Failed> {
    run(|| {
        let format = RANGES.with_borrow_mut(|formats| match formats.get(options) {
            Some(format) => Ok::<_, UErrorCode>(format),
            None => formats.add(*options, LocalizedNumberRangeFormatter::new(macros(options)?, true)),
        })?;
        let mut result = UFormattedNumberRangeData::new();
        set(&mut result.quantity1, start)?;
        set(&mut result.quantity2, end)?;
        let is_zero = |text: &[u8]| matches!(text, b"0" | b"-0");
        let are_equal = result.quantity1 == result.quantity2 || (is_zero(start.text) && is_zero(end.text));
        format.format(&mut result, are_equal)?;
        let units = result.base.terminated_text();
        let units = try_to_vec(units.strip_suffix(&[0]).unwrap_or(units))?;
        if !has_parts {
            return Formatted::text_only(units);
        }
        let (mut positions, mut spans) = (Vec::new(), Vec::new());
        let mut position = ConstrainedFieldPosition::default();
        while result.base.next_position(&mut position) {
            let (from, to) = (position.start() as usize, position.limit() as usize);
            if position.category() == UFIELD_CATEGORY_NUMBER_RANGE_SPAN {
                let source = if position.field() == 0 { Source::Start } else { Source::End };
                try_push(&mut spans, (source, from..to))?;
            } else {
                try_push(&mut positions, (position.field(), from, to))?;
            }
        }
        let is_unit = options.style == options::STYLE_UNIT;
        let fields = try_collect(positions.into_iter().map(|(field, from, to)| {
            let is_end = spans
                .iter()
                .any(|(source, range)| *source == Source::End && range.contains(&from));
            Field {
                kind: part_type(field, Kind::of(if is_end { end.text } else { start.text }), is_unit),
                start: from,
                end: to,
            }
        }))?;
        Formatted::new(units, fields, &spans)
    })
}

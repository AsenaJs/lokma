//! `Intl.PluralRules`, `Intl.ListFormat` and `Intl.RelativeTimeFormat` of the languages that `bun_intl` has no words
//! for.

use super::locale;
use super::number::{Value, set};
use super::recent::Recent;
use super::text::owned;
use super::{Failed, run};
use crate::common::locid::Locale;
use crate::common::memory::{try_push, try_to_vec};
use crate::common::uenum::{Item, StringEnumeration};
use crate::common::utypes::{U_UNSUPPORTED_ERROR, UErrorCode};
use crate::i18n::formattedvalue::{ConstrainedFieldPosition, FormattedValue};
use crate::i18n::listformatter::ListFormatter;
use crate::i18n::number_fluent::{LocalizedNumberFormatter, UFormattedNumberData};
use crate::i18n::number_skeletons;
use crate::i18n::numfmt::NumberFormat;
use crate::i18n::plurrule::{PluralRules, UPLURAL_TYPE_CARDINAL, UPLURAL_TYPE_ORDINAL};
use crate::i18n::reldatefmt::{Numeric, RelativeDateTimeFormatter, Style};
use crate::i18n::unicode::uformattedvalue::{
    UFIELD_CATEGORY_LIST, UFIELD_CATEGORY_NUMBER, UFIELD_CATEGORY_RELATIVE_DATETIME,
};
use std::cell::RefCell;

thread_local! {
    static RULES: RefCell<Recent<(u32, bool), PluralRules>> = const { RefCell::new(Recent::new()) };
    static LISTS: RefCell<Recent<(u32, u8, u8), ListFormatter>> = const { RefCell::new(Recent::new()) };
    static TIMES: RefCell<Recent<(u32, u8), RelativeDateTimeFormatter>> = const { RefCell::new(Recent::new()) };
    static DIGITS: RefCell<Recent<(u32, Vec<u16>), LocalizedNumberFormatter>> = const { RefCell::new(Recent::new()) };
}

fn icu_locale(id: u32) -> Result<Locale, UErrorCode> {
    let entry = locale::entry(id).ok_or(U_UNSUPPORTED_ERROR)?;
    Ok(Locale::new(Some(entry.icu)))
}

fn rules(id: u32, is_ordinal: bool) -> Result<std::rc::Rc<PluralRules>, UErrorCode> {
    RULES.with_borrow_mut(|known| match known.get(&(id, is_ordinal)) {
        Some(rules) => Ok(rules),
        None => {
            let kind = if is_ordinal { UPLURAL_TYPE_ORDINAL } else { UPLURAL_TYPE_CARDINAL };
            let rules = PluralRules::for_locale(&icu_locale(id)?, kind)?;
            known.add((id, is_ordinal), rules)
        }
    })
}

/// A number as the digit options of `skeleton` write it in this language.
fn digits(id: u32, skeleton: &[u16], text: &[u8]) -> Result<UFormattedNumberData, UErrorCode> {
    let format = DIGITS.with_borrow_mut(|known| {
        match known.find(|(known_id, known_skeleton)| *known_id == id && known_skeleton == skeleton) {
            Some(format) => Ok::<_, UErrorCode>(format),
            None => {
                let macros = number_skeletons::parse(skeleton, icu_locale(id)?)?;
                known.add((id, try_to_vec(skeleton)?), LocalizedNumberFormatter::new(macros))
            }
        }
    })?;
    let mut result = UFormattedNumberData::new();
    set(&mut result.quantity, Value { text, is_double: false })?;
    format.format(&mut result)?;
    Ok(result)
}

/// The plural category of one number, or of the range from `start` to `end`.
pub fn plural(id: u32, is_ordinal: bool, skeleton: &[u16], start: &[u8], end: Option<&[u8]>) -> Result<String, Failed> {
    run(|| {
        let rules = rules(id, is_ordinal)?;
        let first = digits(id, skeleton, start)?;
        let keyword = match end {
            None => rules.select_keyword(&first.quantity),
            Some(end) => {
                let last = digits(id, skeleton, end)?;
                rules.select_range(&first.quantity, &last.quantity).keyword()
            }
        };
        owned(keyword.to_str().unwrap_or_default())
    })
}

pub fn plural_categories(id: u32, is_ordinal: bool) -> Result<Vec<String>, Failed> {
    run(|| {
        let mut keywords = rules(id, is_ordinal)?.get_keywords();
        let mut result = Vec::new();
        while let Some(item) = keywords.next()? {
            if let Item::Chars(keyword) = item {
                try_push(&mut result, owned(keyword.to_str().unwrap_or_default())?)?;
            }
        }
        Ok(result)
    })
}

/// The list as one text, and where each element that is not empty starts and ends in it, in the order of the text. `kind` is `conjunction`,
/// `disjunction` or `unit` as 0 to 2, `width` is `long`, `short` or `narrow`.
pub fn list(id: u32, kind: u8, width: u8, elements: &[&[u16]]) -> Result<(Vec<u16>, Vec<u32>), Failed> {
    const STYLES: [[&[u8]; 3]; 3] = [
        [b"standard", b"standard-short", b"standard-narrow"],
        [b"or", b"or-short", b"or-narrow"],
        [b"unit", b"unit-short", b"unit-narrow"],
    ];
    run(|| {
        let style = STYLES.get(usize::from(kind)).and_then(|widths| widths.get(usize::from(width)));
        let style = style.ok_or(U_UNSUPPORTED_ERROR)?;
        if elements.is_empty() {
            return Ok((Vec::new(), Vec::new()));
        }
        let key = (id, kind, width);
        let format = LISTS.with_borrow_mut(|known| match known.get(&key) {
            Some(format) => Ok::<_, UErrorCode>(format),
            None => known.add(key, ListFormatter::create_instance(&icu_locale(id)?, style)?),
        })?;
        let formatted = format.format(elements)?;
        let mut starts = Vec::new();
        let mut position = ConstrainedFieldPosition::default();
        position.constrain_category(UFIELD_CATEGORY_LIST);
        while formatted.next_position(&mut position) {
            try_push(&mut starts, position.start() as u32)?;
            try_push(&mut starts, position.limit() as u32)?;
        }
        Ok((try_to_vec(formatted.text())?, starts))
    })
}

/// `style` is `long`, `short` or `narrow` as 0 to 2, `unit` is a `URelativeDateTimeUnit`.
pub fn relative(id: u32, style: u8, is_auto: bool, unit: i32, value: &[u8]) -> Result<Vec<u16>, Failed> {
    run(|| {
        let formatted = relative_value(id, style, is_auto, unit, value)?;
        let text = formatted.terminated_text();
        try_to_vec(text.get(..text.len().saturating_sub(1)).unwrap_or_default())
    })
}

/// Where the number and the fields of the number are in that text, three values each: start, limit, field. The field of
/// the whole number is `u32::MAX`.
pub fn relative_fields(id: u32, style: u8, is_auto: bool, unit: i32, value: &[u8]) -> Result<Vec<u32>, Failed> {
    run(|| {
        let formatted = relative_value(id, style, is_auto, unit, value)?;
        let mut fields = Vec::new();
        let mut position = ConstrainedFieldPosition::default();
        while formatted.next_position(&mut position) {
            let field = match position.category() {
                UFIELD_CATEGORY_RELATIVE_DATETIME => u32::MAX,
                UFIELD_CATEGORY_NUMBER => position.field() as u32,
                _ => continue,
            };
            for value in [position.start() as u32, position.limit() as u32, field] {
                try_push(&mut fields, value)?;
            }
        }
        Ok(fields)
    })
}

fn relative_value(
    id: u32,
    style: u8,
    is_auto: bool,
    unit: i32,
    value: &[u8],
) -> Result<impl FormattedValue + use<>, UErrorCode> {
    let format = TIMES.with_borrow_mut(|known| {
            if let Some(format) = known.get(&(id, style)) {
                return Ok::<_, UErrorCode>(format);
            }
            let width = match style {
                0 => Style::Long,
                1 => Style::Short,
                _ => Style::Narrow,
            };
            let locale = icu_locale(id)?;
            let numbers = NumberFormat::for_relative_times(&NumberFormat::create_shared_instance(&locale)?)?;
            known.add((id, style), RelativeDateTimeFormatter::new(&locale, numbers, width)?)
        })?;
        let value = std::str::from_utf8(value).ok().and_then(|text| text.parse().ok());
        let numeric = if is_auto { Numeric::Auto } else { Numeric::Always };
        format.format_to_value(value.ok_or(U_UNSUPPORTED_ERROR)?, unit, numeric)
}

//! The questions of `src/js/internal/intl.ts`, which has the classes of `Intl` that are written in JavaScript. A question
//! is a number and texts in UTF-16, an answer is one text. Where it has several parts, each is followed by a NUL.

use super::locale::{self, Keywords, Request};
use super::text::utf16_string;
use super::{info, names, run, segments, words};
use crate::common::charstr::decimal;
use crate::common::utypes::UErrorCode;
use crate::common::memory::{try_collect, try_extend, try_extend_from_slice, try_push, try_to_vec};
use std::str::FromStr;

/// `RESOLVE`: which locale a list of tags gets. Texts: the tags, each followed by a NUL; `1` if the keyword `nu` counts;
/// the option `numberingSystem` or nothing. Parts: the number of the locale, its tag, its numbering system.
pub const RESOLVE: u8 = 0;
/// `PLURAL`: the category of a number. Texts: the number of the locale, `cardinal` or `ordinal`, the skeleton of the
/// digit options, the number, and for a range its end.
pub const PLURAL: u8 = 1;
/// `PLURAL_CATEGORIES`: the categories of a language. Texts: the number of the locale, `cardinal` or `ordinal`. One part
/// for each.
pub const PLURAL_CATEGORIES: u8 = 2;
/// `LIST`: a list. Texts: the number of the locale, the type and the style as numbers, the elements. The answer is the
/// start of every element that is not empty in units of two, after their count in two units, and then the list.
pub const LIST: u8 = 3;
/// `RELATIVE`: a relative time. Texts: the number of the locale, the style as a number, `1` for `numeric: "auto"`, the
/// unit as `URelativeDateTimeUnit` numbers it, the value.
pub const RELATIVE: u8 = 4;
/// `NAME`: a display name. Texts: the number of the locale, the type and the style as numbers, `1` for dialect names,
/// the code.
pub const NAME: u8 = 5;
/// `SEGMENT`: the segments of a text. Texts: the number of the locale, the granularity as a number, the text. Three
/// units for each segment: its end in two, then `1` if it is a word.
pub const SEGMENT: u8 = 6;
/// `LIKELY`: a tag with the likely subtags added, or with `1` as the second text as few as give the same.
pub const LIKELY: u8 = 7;
/// `PREFERENCES`: what the locale of a tag prefers. Texts: the tag, one of the numbers of `info`. One part for each.
pub const PREFERENCES: u8 = 8;
/// `TIME_SEPARATOR`: what a language writes between hours and minutes. Texts: the number of the locale.
pub const TIME_SEPARATOR: u8 = 9;

/// `REPLACED`: whether the English words of `bun_intl` do not count, because files can replace the data of ICU, or native
/// code of the program has set another default locale. The answer is empty, and there is none if they count.
pub const REPLACED: u8 = 10;
/// `RELATIVE_FIELDS`: where the fields of the number are in a relative time. Texts: those of `RELATIVE`.
pub const RELATIVE_FIELDS: u8 = 11;

fn to_string(text: &[u16]) -> Option<String> {
    run(|| utf16_string(text)).ok()
}

fn to_bytes(text: &[u16]) -> Option<Vec<u8>> {
    to_string(text).map(String::into_bytes)
}

fn number<T: FromStr>(text: &[u16]) -> Option<T> {
    to_string(text)?.parse().ok()
}

fn is(text: &[u16], word: &str) -> bool {
    text.iter().copied().eq(word.encode_utf16())
}

fn wide(text: &str) -> Option<Vec<u16>> {
    run(|| try_collect(text.encode_utf16())).ok()
}

fn parts<'a>(parts: impl IntoIterator<Item = &'a str>) -> Option<Vec<u16>> {
    run(|| {
        let mut result = Vec::new();
        for part in parts {
            try_extend(&mut result, part.encode_utf16())?;
            try_push(&mut result, 0)?;
        }
        Ok(result)
    })
    .ok()
}

fn two_units(value: u32) -> [u16; 2] {
    [value as u16, (value >> 16) as u16]
}

/// `None` if there is no such question, or ICU cannot answer it.
pub fn ask(question: u8, texts: &[&[u16]]) -> Option<Vec<u16>> {
    match (question, texts) {
        (RESOLVE, [tags, has_numbering, numbering]) => {
            let (id, _) = locale::resolve(Request {
                tags: &to_bytes(tags)?,
                keywords: if has_numbering.is_empty() { Keywords::None } else { Keywords::Numbers },
                numbering: &to_bytes(numbering)?,
                calendar: b"",
                hour_cycle: 0,
                has_hour12: false,
            })
            .ok()?;
            let digits = decimal(id.into());
            parts([std::str::from_utf8(&digits).ok()?, locale::tag(id), locale::numbering(id)])
        }
        (PLURAL, [id, kind, skeleton, start, rest @ ..]) => {
            let is_ordinal = is(kind, "ordinal");
            let end = match rest.first() {
                Some(end) => Some(to_bytes(end)?),
                None => None,
            };
            let found = words::plural(number(id)?, is_ordinal, skeleton, &to_bytes(start)?, end.as_deref());
            wide(&found.ok()?)
        }
        (PLURAL_CATEGORIES, [id, kind]) => {
            let found = words::plural_categories(number(id)?, is(kind, "ordinal")).ok()?;
            parts(found.iter().map(String::as_str))
        }
        (LIST, [id, kind, width, elements @ ..]) => {
            let (text, starts) = words::list(number(id)?, number(kind)?, number(width)?, elements).ok()?;
            run(|| {
                let mut result = try_to_vec(&two_units(starts.len() as u32 / 2))?;
                try_extend(&mut result, starts.into_iter().flat_map(two_units))?;
                try_extend_from_slice(&mut result, &text)?;
                Ok(result)
            })
            .ok()
        }
        (RELATIVE, [id, style, numeric, unit, value]) => {
            let is_auto = !numeric.is_empty();
            words::relative(number(id)?, number(style)?, is_auto, number(unit)?, &to_bytes(value)?).ok()
        }
        (RELATIVE_FIELDS, [id, style, numeric, unit, value]) => {
            let is_auto = !numeric.is_empty();
            let found = words::relative_fields(number(id)?, number(style)?, is_auto, number(unit)?, &to_bytes(value)?);
            run(|| try_collect(found.map_err(|failed| UErrorCode(failed.0))?.into_iter().flat_map(two_units))).ok()
        }
        (NAME, [id, kind, width, dialect, code]) => {
            let is_dialect = !dialect.is_empty();
            names::name(number(id)?, number(kind)?, number(width)?, is_dialect, &to_bytes(code)?).ok()?
        }
        (SEGMENT, [id, granularity, text]) => {
            let found = segments::boundaries(number(id)?, number(granularity)?, text).ok()?;
            let segment = |(end, is_word): (u32, bool)| {
                let [low, high] = two_units(end);
                [low, high, u16::from(is_word)]
            };
            run(|| try_collect(found.into_iter().flat_map(segment))).ok()
        }
        (LIKELY, [tag, minimized]) => {
            let found = info::likely(&to_string(tag)?, !minimized.is_empty()).ok()?;
            wide(&found)
        }
        (PREFERENCES, [tag, what]) => {
            let found = info::preferences(&to_string(tag)?, number(what)?).ok()?;
            parts(found.iter().map(String::as_str))
        }
        (TIME_SEPARATOR, [id]) => info::time_separator(number(id)?).ok(),
        (REPLACED, []) => {
            (super::reads_files() || run(locale::default_tag).ok()? != "en-US").then(Vec::new)
        }
        _ => None,
    }
}

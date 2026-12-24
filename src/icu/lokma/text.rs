//! A text of ICU with the types of its parts.

use crate::common::memory::{try_concat, try_filled, try_push, try_to_vec, try_with_capacity};
use crate::common::utypes::UErrorCode;
use std::ops::Range;

/// Which end of a range a part belongs to.
#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) enum Source {
    Shared,
    Start,
    End,
}

impl Source {
    fn name(self) -> &'static str {
        match self {
            Self::Shared => "shared",
            Self::Start => "startRange",
            Self::End => "endRange",
        }
    }
}

/// A field of ICU, in units of UTF-16.
#[derive(Clone, Copy)]
pub(super) struct Field {
    pub(super) kind: &'static str,
    pub(super) start: usize,
    pub(super) end: usize,
}

struct Part {
    kind: &'static str,
    range: Range<usize>,
    source: Source,
}

pub struct Formatted {
    text: Vec<u16>,
    parts: Vec<Part>,
    /// Empty, with room for the text or the list, so that writing them does not allocate.
    output: String,
}

/// Appends `units` as UTF-8, with U+FFFD for a surrogate without its pair. That is at most three bytes for a unit, for which
/// `result` has room.
fn append_utf16(result: &mut String, units: &[u16]) {
    result.extend(char::decode_utf16(units.iter().copied()).map(|c| c.unwrap_or(char::REPLACEMENT_CHARACTER)));
}

/// An empty text with room for `capacity` bytes.
fn room(capacity: usize) -> Result<String, UErrorCode> {
    try_with_capacity(capacity).map(to_text)
}

/// `String::from_utf16_lossy`
pub(super) fn utf16_string(units: &[u16]) -> Result<String, UErrorCode> {
    let mut result = room(units.len().saturating_mul(3))?;
    append_utf16(&mut result, units);
    Ok(result)
}

/// The text of bytes that are UTF-8, without a copy.
pub(super) fn to_text(bytes: Vec<u8>) -> String {
    String::from_utf8(bytes).unwrap_or_default()
}

/// A copy of `text`.
pub(super) fn owned(text: &str) -> Result<String, UErrorCode> {
    try_to_vec(text.as_bytes()).map(to_text)
}

pub(super) fn joined(parts: &[&str]) -> Result<String, UErrorCode> {
    let mut result = try_with_capacity(parts.iter().map(|part| part.len()).sum())?;
    for part in parts {
        result.extend_from_slice(part.as_bytes());
    }
    Ok(to_text(result))
}

/// `text`, which is kept for the life of the process.
pub(super) fn leaked(text: &str) -> Result<&'static str, UErrorCode> {
    let copy = try_concat(&[text.as_bytes()])?.leak();
    Ok(std::str::from_utf8(copy).unwrap_or_default())
}

/// JavaScriptCore writes the narrow no-break space and the thin space of dates as a space.
pub(super) fn with_plain_spaces(text: &mut [u16]) {
    for unit in text {
        if matches!(unit, 0x202f | 0x2009) {
            *unit = 0x20;
        }
    }
}

impl Formatted {
    pub(super) fn text_only(text: Vec<u16>) -> Result<Self, UErrorCode> {
        let output = room(text.len().saturating_mul(3))?;
        Ok(Self {
            text,
            parts: Vec::new(),
            output,
        })
    }

    /// The smallest field at a place gives its type, so a group separator divides an integer. What no field covers is a
    /// literal, and literals beside each other are one part of the first one's source. `spans` are the two ends of a range.
    pub(super) fn new(text: Vec<u16>, fields: Vec<Field>, spans: &[(Source, Range<usize>)]) -> Result<Self, UErrorCode> {
        let mut owners = try_filled(0usize, text.len())?;
        for (index, field) in fields.iter().enumerate() {
            let length = field.end.saturating_sub(field.start);
            for owner in owners.get_mut(field.start..field.end).unwrap_or_default() {
                let is_smaller = owner
                    .checked_sub(1)
                    .and_then(|other| fields.get(other))
                    .is_some_and(|other| other.end - other.start < length);
                if !is_smaller {
                    *owner = index + 1;
                }
            }
        }
        let source_at = |at: usize| {
            spans
                .iter()
                .find(|(_, range)| range.contains(&at))
                .map_or(Source::Shared, |&(source, _)| source)
        };
        let mut parts: Vec<Part> = Vec::new();
        let mut last = None;
        for (at, &owner) in owners.iter().enumerate() {
            let here = Some((owner, source_at(at)));
            if (here == last || (owner == 0 && last.is_some_and(|(before, _)| before == 0)))
                && let Some(part) = parts.last_mut()
            {
                part.range.end = at + 1;
                continue;
            }
            last = here;
            let kind = owner
                .checked_sub(1)
                .and_then(|index| fields.get(index))
                .map_or("literal", |field| field.kind);
            try_push(&mut parts, Part {
                kind,
                range: at..at + 1,
                source: source_at(at),
            })?;
        }
        let names: usize = parts.iter().map(|part| part.kind.len() + part.source.name().len() + 3).sum();
        let output = room(text.len().saturating_mul(3).saturating_add(names))?;
        Ok(Self { text, parts, output })
    }

    pub fn into_text(mut self) -> String {
        append_utf16(&mut self.output, &self.text);
        self.output
    }

    /// The type and the text of every part, and with `has_source` which end it belongs to, each followed by a NUL.
    pub fn into_list(self, has_source: bool) -> String {
        let mut list = self.output;
        for part in &self.parts {
            list.push_str(part.kind);
            list.push('\0');
            append_utf16(&mut list, self.text.get(part.range.clone()).unwrap_or_default());
            list.push('\0');
            if has_source {
                list.push_str(part.source.name());
                list.push('\0');
            }
        }
        list
    }
}

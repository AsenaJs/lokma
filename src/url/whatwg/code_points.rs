//! The percent-encode sets and the forbidden code points of the URL Standard, and percent-encoding.

use bun_core::strings::CodeUnits;

/// <https://url.spec.whatwg.org/#c0-control-percent-encode-set>
pub(super) const CONTROL: u16 = 1 << 0;
/// <https://url.spec.whatwg.org/#fragment-percent-encode-set>
pub(super) const FRAGMENT: u16 = 1 << 1;
/// <https://url.spec.whatwg.org/#query-percent-encode-set>
pub(super) const QUERY: u16 = 1 << 2;
/// <https://url.spec.whatwg.org/#special-query-percent-encode-set>
pub(super) const SPECIAL_QUERY: u16 = 1 << 3;
/// <https://url.spec.whatwg.org/#path-percent-encode-set>
pub(super) const PATH: u16 = 1 << 4;
/// <https://url.spec.whatwg.org/#userinfo-percent-encode-set>
pub(super) const USERINFO: u16 = 1 << 5;
/// <https://url.spec.whatwg.org/#forbidden-host-code-point>
const FORBIDDEN_HOST: u16 = 1 << 6;
/// <https://url.spec.whatwg.org/#forbidden-domain-code-point>
const FORBIDDEN_DOMAIN: u16 = 1 << 7;
/// What the path state does not copy: [`PATH`], and what separates two segments.
pub(super) const PATH_STOP: u16 = 1 << 8;
/// What the opaque path state does not copy.
pub(super) const OPAQUE_PATH_STOP: u16 = 1 << 9;
/// `+`, `-`, `.`, letters and digits.
const SCHEME: u16 = 1 << 10;

static CLASSES: [u16; 128] = {
    const fn add(classes: &mut [u16; 128], members: &[u8], class: u16) {
        let mut index = 0;
        while index < members.len() {
            classes[members[index] as usize] |= class;
            index += 1;
        }
    }

    let mut classes = [0; 128];
    let mut unit = 0;
    while unit < 128 {
        let ascii = unit as u8;
        if ascii.is_ascii_control() {
            classes[unit] |= CONTROL
                | FRAGMENT
                | QUERY
                | SPECIAL_QUERY
                | PATH
                | USERINFO
                | FORBIDDEN_DOMAIN
                | PATH_STOP
                | OPAQUE_PATH_STOP;
        }
        if ascii.is_ascii_alphanumeric() {
            classes[unit] |= SCHEME;
        }
        unit += 1;
    }
    add(&mut classes, b"+-.", SCHEME);
    add(&mut classes, b" \"<>`", FRAGMENT);
    add(&mut classes, b" \"#<>", QUERY);
    add(&mut classes, b" \"#<>'", SPECIAL_QUERY);
    add(&mut classes, b" \"#<>?^`{}", PATH);
    add(&mut classes, b" \"#<>?^`{}/:;=@[\\]|", USERINFO);
    add(
        &mut classes,
        b"\0\t\n\r #/:<>?@[\\]^|",
        FORBIDDEN_HOST | FORBIDDEN_DOMAIN,
    );
    add(&mut classes, b"%", FORBIDDEN_DOMAIN);
    add(&mut classes, b" \"#<>?^`{}/\\", PATH_STOP);
    add(&mut classes, b" ?#", OPAQUE_PATH_STOP);
    classes
};

#[inline]
fn is_ascii_in(unit: u32, class: u16) -> bool {
    CLASSES
        .get(unit as usize)
        .is_some_and(|classes| classes & class != 0)
}

/// What is not ASCII is in every percent-encode set.
#[inline]
pub(super) fn is_in(unit: u32, set: u16) -> bool {
    CLASSES
        .get(unit as usize)
        .is_none_or(|classes| classes & set != 0)
}

/// WebKit looks at the lower 16 bits, so U+20020 is forbidden as a space is.
pub(super) fn is_forbidden_in_host(code_point: u32) -> bool {
    is_ascii_in(code_point & 0xffff, FORBIDDEN_HOST)
}

pub(super) fn is_forbidden_in_domain(unit: u8) -> bool {
    is_ascii_in(unit.into(), FORBIDDEN_DOMAIN)
}

#[inline]
pub(super) fn is_in_scheme(unit: u32) -> bool {
    is_ascii_in(unit, SCHEME)
}

pub(super) fn is_ascii_alphabetic(unit: u32) -> bool {
    u8::try_from(unit).is_ok_and(|it| it.is_ascii_alphabetic())
}

#[inline]
pub(super) fn is_tab_or_newline(unit: u32) -> bool {
    matches!(unit, 0x09 | 0x0a | 0x0d)
}

pub(super) fn is_control_or_space(unit: u32) -> bool {
    unit <= 0x20
}

/// What [`unit`] gives behind the end. It is no code point.
pub(super) const END: u32 = u32::MAX;

/// A code unit of Latin-1 or UTF-16.
pub(super) trait Unit: Copy + Into<u32> {
    /// The first code point, or an unpaired surrogate, and its length. `units` is not empty.
    fn first_code_point(units: &[Self]) -> (u32, usize);
    /// `units` are ASCII.
    fn append_ascii(units: &[Self], out: &mut Vec<u8>);
}

impl Unit for u8 {
    #[inline]
    fn first_code_point(units: &[Self]) -> (u32, usize) {
        (units[0].into(), 1)
    }
    #[inline]
    fn append_ascii(units: &[Self], out: &mut Vec<u8>) {
        out.extend_from_slice(units);
    }
}

impl Unit for u16 {
    #[inline]
    fn first_code_point(units: &[Self]) -> (u32, usize) {
        let lead = u32::from(units[0]);
        match units.get(1) {
            Some(&trail @ 0xdc00..=0xdfff) if (0xd800..0xdc00).contains(&lead) => {
                let low = u32::from(trail) - 0xdc00;
                (0x10000 + ((lead - 0xd800) << 10) + low, 2)
            }
            _ => (lead, 1),
        }
    }
    #[inline]
    fn append_ascii(units: &[Self], out: &mut Vec<u8>) {
        out.extend(units.iter().map(|&unit| unit as u8));
    }
}

/// The code unit at `index`, or [`END`].
#[inline]
pub(super) fn unit<T: Unit>(units: &[T], index: usize) -> u32 {
    units.get(index).map_or(END, |&unit| unit.into())
}

#[inline]
pub(super) fn skip_tabs_and_newlines<T: Unit>(units: &[T], mut index: usize) -> usize {
    while is_tab_or_newline(unit(units, index)) {
        index += 1;
    }
    index
}

/// The index of what follows the code unit at `index`, but for tabs and newlines.
#[inline]
pub(super) fn next<T: Unit>(units: &[T], index: usize) -> usize {
    skip_tabs_and_newlines(units, index + 1)
}

pub(super) fn for_each_code_point(text: CodeUnits<'_>, mut each: impl FnMut(u32)) {
    fn visit<T: Unit>(mut units: &[T], each: &mut impl FnMut(u32)) {
        while !units.is_empty() {
            let (code_point, length) = T::first_code_point(units);
            each(code_point);
            units = &units[length..];
        }
    }
    match text {
        CodeUnits::U8(units) => visit(units, &mut each),
        CodeUnits::U16(units) => visit(units, &mut each),
    }
}

fn push_percent_encoded(out: &mut Vec<u8>, byte: u8) {
    const DIGITS: [u8; 16] = *b"0123456789ABCDEF";
    let digit = |nibble: u8| DIGITS[usize::from(nibble & 0xf)];
    out.extend_from_slice(&[b'%', digit(byte >> 4), digit(byte)]);
}

/// <https://url.spec.whatwg.org/#utf-8-percent-encode>. An unpaired surrogate becomes U+FFFD.
pub(super) fn push_utf8_percent_encoded(out: &mut Vec<u8>, code_point: u32) {
    let character = char::from_u32(code_point).unwrap_or(char::REPLACEMENT_CHARACTER);
    for &byte in character.encode_utf8(&mut [0; 4]).as_bytes() {
        push_percent_encoded(out, byte);
    }
}

/// `code_point`, percent-encoded if it is in `set`.
#[inline]
pub(super) fn push_encoded(out: &mut Vec<u8>, code_point: u32, set: u16) {
    if is_in(code_point, set) {
        push_utf8_percent_encoded(out, code_point);
    } else {
        out.push(code_point as u8);
    }
}

/// The byte that a `%` and two digits at the start of `text` stand for.
pub(super) fn percent_encoded_byte(text: &[u8]) -> Option<u8> {
    let &[b'%', high, low] = text.first_chunk()? else {
        return None;
    };
    let digit = |unit: u8| char::from(unit).to_digit(16);
    Some((digit(high)? << 4 | digit(low)?) as u8)
}

/// <https://url.spec.whatwg.org/#percent-decode>, of what follows `start`, in place.
pub(super) fn percent_decode_from(text: &mut Vec<u8>, start: usize) {
    let (mut from, mut to) = (start, start);
    while from < text.len() {
        let (byte, length) = match percent_encoded_byte(&text[from..]) {
            Some(byte) => (byte, 3),
            None => (text[from], 1),
        };
        text[to] = byte;
        from += length;
        to += 1;
    }
    text.truncate(to);
}

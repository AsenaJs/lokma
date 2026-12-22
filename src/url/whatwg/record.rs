//! Where the parts of a serialized URL are.
//! Derived from WebKit's `URL.h` and `URL.cpp`, Copyright (C) 2003-2025 Apple Inc., 2012 Research In Motion Limited (BSD-2-Clause, LICENSE.md).

use bun_core::strings::CodeUnits;

use super::code_points::{Unit as _, percent_decode_from};

/// Offsets into the serialization, as `WTF::URL` has them. All are zero for a URL that is not valid.
#[derive(Clone, Copy, Default, PartialEq, Eq, Debug)]
pub(super) struct Offsets {
    pub(super) is_valid: bool,
    pub(super) is_http_family: bool,
    pub(super) has_opaque_path: bool,
    /// With the `:`. Zero if there is no port.
    pub(super) port_length: u8,
    pub(super) scheme_end: u32,
    pub(super) user_start: u32,
    pub(super) user_end: u32,
    pub(super) password_end: u32,
    pub(super) host_end: u32,
    pub(super) path_after_last_slash: u32,
    pub(super) path_end: u32,
    pub(super) query_end: u32,
}

impl Offsets {
    pub(super) fn host_start(&self) -> usize {
        self.password_end as usize + usize::from(self.password_end != self.user_start)
    }

    pub(super) fn port_end(&self) -> usize {
        self.host_end as usize + usize::from(self.port_length)
    }

    pub(super) fn has_credentials(&self) -> bool {
        self.password_end > self.user_start
    }

    /// The scheme is followed by the path, without `//`.
    pub(super) fn has_no_authority(&self) -> bool {
        self.user_start as usize == self.scheme_end as usize + 1
    }
}

pub(super) fn slice_of(text: CodeUnits<'_>, start: usize, end: usize) -> CodeUnits<'_> {
    match text {
        CodeUnits::U8(units) => CodeUnits::U8(units.get(start..end).unwrap_or_default()),
        CodeUnits::U16(units) => CodeUnits::U16(units.get(start..end).unwrap_or_default()),
    }
}

pub(super) fn length_of(text: CodeUnits<'_>) -> usize {
    match text {
        CodeUnits::U8(units) => units.len(),
        CodeUnits::U16(units) => units.len(),
    }
}

pub(super) fn unit_of(text: CodeUnits<'_>, index: usize) -> Option<u16> {
    match text {
        CodeUnits::U8(units) => units.get(index).map(|&unit| unit.into()),
        CodeUnits::U16(units) => units.get(index).copied(),
    }
}

pub(super) fn is_ascii_at(text: CodeUnits<'_>, index: usize, character: u8) -> bool {
    unit_of(text, index) == Some(character.into())
}

pub(super) fn eq_ascii(text: CodeUnits<'_>, ascii: &[u8]) -> bool {
    match text {
        CodeUnits::U8(units) => units == ascii,
        CodeUnits::U16(units) => units.iter().copied().eq(ascii.iter().map(|&it| it.into())),
    }
}

/// `text` is ASCII.
pub(super) fn append_ascii(text: CodeUnits<'_>, out: &mut Vec<u8>) {
    match text {
        CodeUnits::U8(units) => u8::append_ascii(units, out),
        CodeUnits::U16(units) => u16::append_ascii(units, out),
    }
}

#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) enum Scheme {
    File,
    /// With its default port.
    Special(u16),
    NotSpecial,
}

impl Scheme {
    pub(super) fn of(scheme: CodeUnits<'_>) -> Self {
        const SPECIAL: [(&[u8], Scheme); 6] = [
            (b"https", Scheme::Special(443)),
            (b"http", Scheme::Special(80)),
            (b"file", Scheme::File),
            (b"ws", Scheme::Special(80)),
            (b"wss", Scheme::Special(443)),
            (b"ftp", Scheme::Special(21)),
        ];
        (SPECIAL.into_iter())
            .find(|(name, _)| eq_ascii(scheme, name))
            .map_or(Self::NotSpecial, |(_, it)| it)
    }
}

/// A serialized URL. What is valid is ASCII.
#[derive(Clone, Copy)]
pub(super) struct View<'a> {
    pub(super) text: CodeUnits<'a>,
    pub(super) offsets: &'a Offsets,
}

impl<'a> View<'a> {
    pub(super) fn slice(self, start: usize, end: usize) -> CodeUnits<'a> {
        slice_of(self.text, start, end)
    }

    pub(super) fn length(self) -> usize {
        length_of(self.text)
    }

    /// Behind the `/.` that keeps a path with two slashes at its start from being a host. As WebKit, it takes the start of
    /// `foo:/.a` for one too.
    pub(super) fn path_start(self) -> usize {
        let start = self.offsets.port_end();
        let has_dot = start == self.offsets.scheme_end as usize + 1
            && is_ascii_at(self.text, start, b'/')
            && is_ascii_at(self.text, start + 1, b'.');
        start + if has_dot { 2 } else { 0 }
    }

    /// Behind the `@`, if there is one.
    pub(super) fn credentials_end(self) -> usize {
        let end = self.offsets.password_end as usize;
        let has_at = end != self.offsets.host_end as usize && is_ascii_at(self.text, end, b'@');
        end + usize::from(has_at)
    }

    pub(super) fn protocol(self) -> CodeUnits<'a> {
        self.slice(0, self.offsets.scheme_end as usize)
    }

    pub(super) fn scheme(self) -> Scheme {
        Scheme::of(self.protocol())
    }

    pub(super) fn username(self) -> CodeUnits<'a> {
        self.slice(
            self.offsets.user_start as usize,
            self.offsets.user_end as usize,
        )
    }

    pub(super) fn password(self) -> CodeUnits<'a> {
        let start = self.offsets.user_end as usize + 1;
        self.slice(start, self.offsets.password_end as usize)
    }

    pub(super) fn host(self) -> CodeUnits<'a> {
        self.slice(self.offsets.host_start(), self.offsets.host_end as usize)
    }

    pub(super) fn port(self) -> Option<u16> {
        let digits = self.slice(self.offsets.host_end as usize + 1, self.offsets.port_end());
        if length_of(digits) == 0 {
            return None;
        }
        parse_port_digits(digits)
    }

    pub(super) fn path(self) -> CodeUnits<'a> {
        self.slice(self.path_start(), self.offsets.path_end as usize)
    }

    pub(super) fn query_with_question_mark(self) -> CodeUnits<'a> {
        self.slice(
            self.offsets.path_end as usize,
            self.offsets.query_end as usize,
        )
    }

    pub(super) fn query(self) -> CodeUnits<'a> {
        let start = self.offsets.path_end as usize + 1;
        self.slice(start, self.offsets.query_end as usize)
    }

    pub(super) fn has_fragment(self) -> bool {
        self.offsets.is_valid && self.length() > self.offsets.query_end as usize
    }

    pub(super) fn fragment_with_number_sign(self) -> CodeUnits<'a> {
        let start = self.offsets.query_end as usize;
        self.slice(
            start,
            if self.has_fragment() {
                self.length()
            } else {
                start
            },
        )
    }

    pub(super) fn fragment(self) -> CodeUnits<'a> {
        let start = self.offsets.query_end as usize + 1;
        self.slice(
            start,
            if self.has_fragment() {
                self.length()
            } else {
                start
            },
        )
    }
}

/// `None` if there is anything but digits, or the number is too large.
pub(super) fn parse_port_digits(digits: CodeUnits<'_>) -> Option<u16> {
    (0..length_of(digits)).try_fold(0u16, |port, index| {
        let digit = char::from_u32(unit_of(digits, index)?.into())?.to_digit(10)?;
        port.checked_mul(10)?.checked_add(digit as u16)
    })
}

/// `part` of a URL, percent-decoded. `None` if that is no UTF-8.
pub(super) fn decode_part(part: CodeUnits<'_>) -> Option<Vec<u8>> {
    let mut text = Vec::with_capacity(length_of(part));
    append_ascii(part, &mut text);
    percent_decode_from(&mut text, 0);
    core::str::from_utf8(&text).is_ok().then_some(text)
}

/// The path of a `file:` URL as Windows writes it. What is no UTF-8 stays as it is.
#[cfg(any(windows, test))]
pub(super) fn decode_windows_path(host: CodeUnits<'_>, path: CodeUnits<'_>) -> Vec<u8> {
    let mut encoded = Vec::with_capacity(length_of(path));
    append_ascii(path, &mut encoded);
    let mut out = Vec::with_capacity(length_of(host) + 3 + encoded.len());
    if length_of(host) > 0 {
        out.extend_from_slice(br"\\");
        append_ascii(host, &mut out);
        out.push(b'\\');
    }
    let mut rest = encoded.strip_prefix(b"/").unwrap_or(&encoded);
    while let [first, after @ ..] = rest {
        if let Some(byte) = super::code_points::percent_encoded_byte(rest) {
            out.push(byte);
            rest = &rest[3..];
        } else {
            out.push(if *first == b'/' { b'\\' } else { *first });
            rest = after;
        }
    }
    out
}

//! The text that a setter of `WTF::URL` parses again. `None` if there is nothing to change.
//! Derived from WebKit's `URL.cpp`, Copyright (C) 2004-2025 Apple Inc., 2012 Research In Motion Limited (BSD-2-Clause, LICENSE.md).

use bun_core::strings::CodeUnits;

use super::code_points::{
    USERINFO, for_each_code_point, is_ascii_alphabetic, is_in, is_in_scheme, is_tab_or_newline,
    push_utf8_percent_encoded,
};
use super::parser::{DomainToAscii, TrailingControls};
use super::record::{
    Scheme, View, eq_ascii, is_ascii_at, length_of, parse_port_digits, slice_of, unit_of,
};

pub(super) enum Text {
    Latin1(Vec<u8>),
    Utf16(Vec<u16>),
}

impl Text {
    fn join(parts: &[CodeUnits<'_>]) -> Self {
        let length = parts.iter().map(|&part| length_of(part)).sum();
        if parts.iter().any(|part| matches!(part, CodeUnits::U16(_))) {
            let mut text = Vec::with_capacity(length);
            for part in parts {
                match part {
                    CodeUnits::U8(units) => text.extend(units.iter().map(|&it| u16::from(it))),
                    CodeUnits::U16(units) => text.extend_from_slice(units),
                }
            }
            return Self::Utf16(text);
        }
        let mut text = Vec::with_capacity(length);
        for part in parts {
            if let CodeUnits::U8(units) = part {
                text.extend_from_slice(units);
            }
        }
        Self::Latin1(text)
    }

    pub(super) fn units(&self) -> CodeUnits<'_> {
        match self {
            Self::Latin1(units) => CodeUnits::U8(units),
            Self::Utf16(units) => CodeUnits::U16(units),
        }
    }
}

pub(super) struct Change {
    pub(super) text: Text,
    pub(super) trailing: TrailingControls,
}

fn change(parts: &[CodeUnits<'_>]) -> Option<Change> {
    Some(Change {
        text: Text::join(parts),
        trailing: TrailingControls::Strip,
    })
}

/// Control characters and spaces at the end stay.
fn change_end(parts: &[CodeUnits<'_>]) -> Option<Change> {
    Some(Change {
        text: Text::join(parts),
        trailing: TrailingControls::Keep,
    })
}

fn ascii_if(condition: bool, text: &'static [u8]) -> CodeUnits<'static> {
    CodeUnits::U8(if condition { text } else { b"" })
}

fn index_where(text: CodeUnits<'_>, predicate: impl Fn(u8) -> bool) -> Option<usize> {
    (0..length_of(text)).find(|&index| {
        unit_of(text, index).is_some_and(|unit| u8::try_from(unit).is_ok_and(&predicate))
    })
}

fn last_index_of(text: CodeUnits<'_>, character: u8) -> Option<usize> {
    (0..length_of(text))
        .rev()
        .find(|&index| is_ascii_at(text, index, character))
}

fn contains(text: CodeUnits<'_>, character: u8) -> bool {
    index_where(text, |unit| unit == character).is_some()
}

fn starts_with(text: CodeUnits<'_>, ascii: &[u8]) -> bool {
    eq_ascii(slice_of(text, 0, ascii.len()), ascii)
}

/// UTF-8, percent-encoded where `must_encode` says so. That is every code point that is not ASCII.
fn encode(text: CodeUnits<'_>, must_encode: impl Fn(u32) -> bool) -> Vec<u8> {
    let mut out = Vec::with_capacity(length_of(text));
    for_each_code_point(text, |code_point| {
        if code_point >= 0x80 || must_encode(code_point) {
            push_utf8_percent_encoded(&mut out, code_point);
        } else {
            out.push(code_point as u8);
        }
    });
    out
}

fn canonicalize_scheme(scheme: CodeUnits<'_>) -> Option<Vec<u8>> {
    let mut out = Vec::with_capacity(length_of(scheme));
    for index in 0..length_of(scheme) {
        let unit = u32::from(unit_of(scheme, index)?);
        if is_tab_or_newline(unit) {
            continue;
        }
        if !is_in_scheme(unit) || (out.is_empty() && !is_ascii_alphabetic(unit)) {
            return None;
        }
        out.push((unit as u8).to_ascii_lowercase());
    }
    (!out.is_empty()).then_some(out)
}

/// `host`, in ASCII if that is what the parser would make of it. `None` if it is not valid.
fn encode_host(host: CodeUnits<'_>, domain_to_ascii: DomainToAscii) -> Option<Text> {
    let is_ascii = (0..length_of(host)).all(|it| unit_of(host, it).is_some_and(|it| it < 0x80));
    if is_ascii || length_of(host) > super::MAX_IDN_LENGTH {
        return Some(Text::join(&[host]));
    }
    let name: Vec<u16> = (0..length_of(host))
        .filter_map(|it| unit_of(host, it))
        .collect();
    domain_to_ascii(&name).map(Text::Latin1)
}

/// The URL is valid, but for [`View::with_protocol`].
impl View<'_> {
    fn is_special(self) -> bool {
        self.scheme() != Scheme::NotSpecial
    }

    fn end(self) -> usize {
        self.length()
    }

    fn without(self, start: usize, end: usize) -> Option<Change> {
        if start == end {
            return None;
        }
        change(&[self.slice(0, start), self.slice(end, self.end())])
    }

    pub(super) fn with_protocol(self, value: CodeUnits<'_>) -> Option<Change> {
        let end = index_where(value, |unit| unit == b':').unwrap_or(length_of(value));
        let protocol = canonicalize_scheme(slice_of(value, 0, end))?;
        let protocol = CodeUnits::U8(&protocol);
        if !self.offsets.is_valid {
            return change(&[protocol, CodeUnits::U8(b":"), self.text]);
        }
        let (from, to) = (self.scheme(), Scheme::of(protocol));
        let has_credentials_or_port =
            self.offsets.password_end != self.offsets.user_start || self.port().is_some();
        if (from == Scheme::NotSpecial) != (to == Scheme::NotSpecial)
            || (has_credentials_or_port && to == Scheme::File)
            || (from == Scheme::File && length_of(self.host()) == 0)
        {
            return None;
        }
        let rest = self.slice(self.offsets.scheme_end as usize, self.end());
        change(&[protocol, rest])
    }

    pub(super) fn with_username(self, value: CodeUnits<'_>) -> Option<Change> {
        let (start, end) = (
            self.offsets.user_start as usize,
            self.offsets.user_end as usize,
        );
        let ends_without_at =
            end == self.offsets.password_end as usize && !is_ascii_at(self.text, end, b'@');
        if length_of(value) == 0 {
            let has_no_password =
                end == self.offsets.password_end as usize && end != self.offsets.host_end as usize;
            let removes_at = has_no_password && is_ascii_at(self.text, end, b'@');
            return self.without(start, end + usize::from(removes_at));
        }
        change(&[
            self.slice(0, start),
            ascii_if(self.offsets.has_no_authority(), b"//"),
            CodeUnits::U8(&encode(value, |it| is_in(it, USERINFO))),
            ascii_if(
                end == self.offsets.host_end as usize || ends_without_at,
                b"@",
            ),
            self.slice(end, self.end()),
        ])
    }

    pub(super) fn with_password(self, value: CodeUnits<'_>) -> Option<Change> {
        let user_end = self.offsets.user_end as usize;
        if length_of(value) == 0 {
            let has_no_user = self.offsets.user_start == self.offsets.user_end;
            let end = if has_no_user {
                self.credentials_end()
            } else {
                self.offsets.password_end as usize
            };
            return self.without(user_end, end);
        }
        change(&[
            self.slice(0, user_end),
            ascii_if(user_end == self.offsets.scheme_end as usize + 1, b"//"),
            CodeUnits::U8(b":"),
            CodeUnits::U8(&encode(value, |it| is_in(it, USERINFO))),
            CodeUnits::U8(b"@"),
            self.slice(self.credentials_end(), self.end()),
        ])
    }

    pub(super) fn without_credentials(self) -> Option<Change> {
        self.without(self.offsets.user_start as usize, self.credentials_end())
    }

    /// What comes before the path, a query or a fragment in the value of a host setter.
    fn authority_in(self, value: CodeUnits<'_>) -> CodeUnits<'_> {
        let is_special = self.is_special();
        let is_end = |unit| matches!(unit, b'/' | b'#' | b'?') || (unit == b'\\' && is_special);
        slice_of(
            value,
            0,
            index_where(value, is_end).unwrap_or(length_of(value)),
        )
    }

    pub(super) fn with_host(
        self,
        value: CodeUnits<'_>,
        domain_to_ascii: DomainToAscii,
    ) -> Option<Change> {
        if self.offsets.has_opaque_path {
            return None;
        }
        self.with_only_host(self.authority_in(value), domain_to_ascii)
    }

    fn with_only_host(self, host: CodeUnits<'_>, domain_to_ascii: DomainToAscii) -> Option<Change> {
        if contains(host, b'@') || (contains(host, b':') && !starts_with(host, b"[")) {
            return None;
        }
        self.with_authority(host, None, domain_to_ascii)
    }

    /// `port` is what replaces the port, if it does.
    fn with_authority(
        self,
        host: CodeUnits<'_>,
        port: Option<CodeUnits<'_>>,
        domain_to_ascii: DomainToAscii,
    ) -> Option<Change> {
        let encoded = match self.is_special() {
            true => encode_host(host, domain_to_ascii)?,
            false => Text::join(&[host]),
        };
        let rest = match port {
            Some(_) => self.path_start(),
            None => self.offsets.host_end as usize,
        };
        let port = port.unwrap_or(CodeUnits::U8(b""));
        change(&[
            self.slice(0, self.offsets.host_start()),
            ascii_if(self.offsets.has_no_authority(), b"//"),
            encoded.units(),
            ascii_if(length_of(port) > 0, b":"),
            port,
            self.slice(rest, self.end()),
        ])
    }

    pub(super) fn with_host_and_port(
        self,
        value: CodeUnits<'_>,
        domain_to_ascii: DomainToAscii,
    ) -> Option<Change> {
        if self.offsets.has_opaque_path {
            return None;
        }
        let value = self.authority_in(value);
        let bracket = last_index_of(value, b']');
        let colon = match last_index_of(value, b':') {
            Some(0) => return None,
            Some(colon) if bracket.is_none_or(|it| it < colon) => colon,
            _ => return self.with_only_host(value, domain_to_ascii),
        };
        let host = slice_of(value, 0, colon);
        if contains(host, b'@') || (contains(host, b':') && bracket.is_none()) {
            return None;
        }
        let port = slice_of(value, colon + 1, length_of(value));
        let digits = (0..length_of(port))
            .take_while(|&index| {
                let unit = unit_of(port, index).and_then(|it| u8::try_from(it).ok());
                unit.is_some_and(|it| it.is_ascii_digit())
            })
            .count();
        if digits == 0 {
            return self.with_only_host(host, domain_to_ascii);
        }
        let port = slice_of(port, 0, digits);
        let port = parse_port_digits(port).map_or(CodeUnits::U8(b""), |_| port);
        self.with_authority(host, Some(port), domain_to_ascii)
    }

    pub(super) fn with_port(self, port: Option<u16>) -> Option<Change> {
        let host_end = self.offsets.host_end as usize;
        let Some(port) = port else {
            return self.without(host_end, self.offsets.port_end());
        };
        change(&[
            self.slice(0, host_end),
            CodeUnits::U8(format!(":{port}").as_bytes()),
            self.slice(self.path_start(), self.end()),
        ])
    }

    pub(super) fn with_path(self, value: CodeUnits<'_>) -> Option<Change> {
        let is_special = self.is_special();
        let has_authority = (self.offsets.scheme_end as usize) + 1 < self.path_start();
        let is_absolute = starts_with(value, b"/")
            || (is_special && starts_with(value, b"\\"))
            || (!is_special && length_of(value) == 0 && has_authority);
        let is_like_host = !is_special
            && length_of(self.host()) == 0
            && length_of(value) > 2
            && starts_with(value, b"//");
        change_end(&[
            self.slice(0, self.path_start()),
            ascii_if(!is_absolute, b"/"),
            ascii_if(is_like_host, b"/."),
            CodeUnits::U8(&encode(value, |it| {
                it == u32::from(b'?') || it == u32::from(b'#')
            })),
            self.slice(self.offsets.path_end as usize, self.end()),
        ])
    }

    /// `None` removes the query.
    pub(super) fn with_query(self, value: Option<CodeUnits<'_>>) -> Option<Change> {
        let needs_question_mark = value.is_some_and(|it| !starts_with(it, b"?"));
        change_end(&[
            self.slice(0, self.offsets.path_end as usize),
            ascii_if(needs_question_mark, b"?"),
            value.unwrap_or(CodeUnits::U8(b"")),
            self.slice(self.offsets.query_end as usize, self.end()),
        ])
    }

    pub(super) fn with_fragment(self, value: CodeUnits<'_>) -> Option<Change> {
        change_end(&[
            self.slice(0, self.offsets.query_end as usize),
            CodeUnits::U8(b"#"),
            value,
        ])
    }
}

/// The `file:` URL of a path, before it is parsed. As `pathToFileURL` of Node, it escapes more than the parser does.
pub(super) fn file_url_of_path(path: CodeUnits<'_>, is_windows: bool) -> Vec<u8> {
    let is_slash =
        |index| is_ascii_at(path, index, b'/') || (is_windows && is_ascii_at(path, index, b'\\'));
    let is_share = is_windows && length_of(path) > 2 && is_slash(0) && is_slash(1);
    let (prefix, path): (&[u8], _) = if is_share {
        (b"file://", slice_of(path, 2, length_of(path)))
    } else if starts_with(path, b"/") {
        (b"file://", path)
    } else {
        (b"file:///", path)
    };
    let escaped = encode(path, |unit| {
        matches!(
            u8::try_from(unit),
            Ok(b'\0'
                | b'\t'
                | b'\n'
                | b'\r'
                | b' '
                | b'"'
                | b'#'
                | b'%'
                | b'?'
                | b'['
                | b']'
                | b'^'
                | b'|'
                | b'~')
        ) || (unit == u32::from(b'\\') && !is_windows)
    });
    [prefix, &escaped].concat()
}

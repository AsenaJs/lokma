//! <https://url.spec.whatwg.org/#concept-basic-url-parser>, with the results of `WTF::URLParser`.
//! Derived from WebKit's `URLParser.cpp`, Copyright (C) 2016-2024 Apple Inc. (BSD-2-Clause, LICENSE.md).

use bun_core::strings::CodeUnits;

use super::code_points::{
    CONTROL, END, FRAGMENT, OPAQUE_PATH_STOP, PATH, PATH_STOP, QUERY, SPECIAL_QUERY, USERINFO,
    Unit, is_ascii_alphabetic, is_control_or_space, is_in, is_in_scheme, is_tab_or_newline, next,
    push_encoded, push_utf8_percent_encoded, skip_tabs_and_newlines, unit,
};
use super::record::{Offsets, Scheme, View, append_ascii, length_of};

/// UTS #46 `ToASCII` of a name that is not ASCII. `None` if it is not valid.
pub(super) type DomainToAscii = fn(&[u16]) -> Option<Vec<u8>>;

const MAX_SCHEME_LENGTH: usize = (1 << 26) - 1;

const SLASH: u32 = b'/' as u32;
const BACKSLASH: u32 = b'\\' as u32;
const QUESTION_MARK: u32 = b'?' as u32;
const NUMBER_SIGN: u32 = b'#' as u32;
const COLON: u32 = b':' as u32;

#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) enum TrailingControls {
    Strip,
    /// For a setter: they belong to the new value.
    Keep,
}

/// The serialization of `input` against `base`, which is valid. `None` is failure.
pub(super) fn parse(
    input: CodeUnits<'_>,
    base: Option<View<'_>>,
    trailing: TrailingControls,
    domain_to_ascii: DomainToAscii,
) -> Option<(Vec<u8>, Offsets)> {
    match input {
        CodeUnits::U8(units) => Parser::run(units, base, trailing, domain_to_ascii),
        CodeUnits::U16(units) => Parser::run(units, base, trailing, domain_to_ascii),
    }
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum State {
    NoScheme,
    SpecialRelativeOrAuthority,
    PathOrAuthority,
    Relative,
    RelativeSlash,
    SpecialAuthoritySlashes,
    SpecialAuthorityIgnoreSlashes,
    AuthorityOrHost,
    Host,
    File,
    FileSlash,
    FileHost,
    FilePathStart,
    PathStart,
    Path,
    OpaquePath,
    Query,
    Fragment,
}

/// How much of the base URL is copied.
#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
enum Part {
    Scheme,
    Port,
    PathAfterLastSlash,
    Path,
    Query,
}

pub(super) struct Parser<'i, T> {
    /// Without the control characters and spaces around it.
    input: &'i [T],
    base: Option<View<'i>>,
    pub(super) domain_to_ascii: DomainToAscii,
    pub(super) out: Vec<u8>,
    pub(super) url: Offsets,
    pub(super) is_special: bool,
    pub(super) is_file: bool,
}

fn starts_segment_end(unit: u32) -> bool {
    matches!(unit, SLASH | BACKSLASH | QUESTION_MARK | NUMBER_SIGN | END)
}

/// The index behind a `.` or `%2e`.
fn after_dot<T: Unit>(units: &[T], start: usize) -> Option<usize> {
    const DOT: u32 = b'.' as u32;
    const PERCENT: u32 = b'%' as u32;
    match unit(units, start) {
        DOT => Some(next(units, start)),
        PERCENT => {
            let two = next(units, start);
            let e = next(units, two);
            let is_dot = unit(units, two) == u32::from(b'2')
                && matches!(u8::try_from(unit(units, e)), Ok(b'e' | b'E'));
            is_dot.then(|| next(units, e))
        }
        _ => None,
    }
}

/// The index behind a segment that is one dot, and the slash that follows.
fn after_single_dot_segment<T: Unit>(units: &[T], start: usize) -> Option<usize> {
    let end = after_dot(units, start)?;
    match unit(units, end) {
        SLASH | BACKSLASH => Some(next(units, end)),
        it => starts_segment_end(it).then_some(end),
    }
}

fn after_double_dot_segment<T: Unit>(units: &[T], start: usize) -> Option<usize> {
    after_single_dot_segment(units, after_dot(units, start)?)
}

/// <https://url.spec.whatwg.org/#start-with-a-windows-drive-letter>. The letter, and the index behind the `:` or `|`.
fn windows_drive_letter<T: Unit>(units: &[T], start: usize) -> Option<(u8, usize)> {
    let letter = u8::try_from(unit(units, start)).ok()?;
    let separator = next(units, start);
    let end = next(units, separator);
    let is_drive = letter.is_ascii_alphabetic()
        && matches!(u8::try_from(unit(units, separator)), Ok(b':' | b'|'))
        && starts_segment_end(unit(units, end));
    is_drive.then_some((letter, end))
}

impl<'i, T: Unit> Parser<'i, T> {
    fn run(
        input: &'i [T],
        base: Option<View<'i>>,
        trailing: TrailingControls,
        domain_to_ascii: DomainToAscii,
    ) -> Option<(Vec<u8>, Offsets)> {
        let is_stripped = |unit: &T| is_control_or_space((*unit).into());
        let mut input = input;
        while let [rest @ .., last] = input
            && trailing == TrailingControls::Strip
            && is_stripped(last)
        {
            input = rest;
        }
        while let [first, rest @ ..] = input
            && is_stripped(first)
        {
            input = rest;
        }
        let mut parser = Self {
            input,
            base,
            domain_to_ascii,
            out: Vec::with_capacity(input.len() + 8),
            url: Offsets::default(),
            is_special: false,
            is_file: false,
        };
        if input.is_empty() {
            parser.copy_base_without_fragment()?;
        } else {
            parser.parse()?;
        }
        parser.check_length()?;
        parser.keep_path_from_being_a_host();
        parser.check_length()?;
        parser.url.is_valid = true;
        Some((parser.out, parser.url))
    }

    /// `None` if the result is longer than a string can be. Up to there every offset is exact.
    fn check_length(&self) -> Option<()> {
        (self.out.len() <= bun_core::string::WTF_STRING_MAX_LENGTH).then_some(())
    }

    pub(super) fn position(&self) -> u32 {
        u32::try_from(self.out.len()).unwrap_or(u32::MAX)
    }

    fn base_of_file(&self) -> Option<View<'i>> {
        self.base.filter(|base| base.scheme() == Scheme::File)
    }

    fn copy_base_without_fragment(&mut self) -> Option<()> {
        let base = self.base.filter(|base| !base.offsets.has_opaque_path)?;
        append_ascii(
            base.slice(0, base.offsets.query_end as usize),
            &mut self.out,
        );
        self.url = *base.offsets;
        self.is_special = base.scheme() != Scheme::NotSpecial;
        Some(())
    }

    /// As WebKit, it does not say that an opaque path has been copied, so `#x` against `foo:a` gives a URL whose path can be
    /// set. `new URL()` of the result knows better.
    fn copy_base(&mut self, base: View<'_>, until: Part) {
        let from = base.offsets;
        let length = match until {
            Part::Scheme => from.scheme_end as usize,
            Part::Port => from.port_end(),
            Part::PathAfterLastSlash => from.path_after_last_slash as usize,
            Part::Path => from.path_end as usize,
            Part::Query => from.query_end as usize,
        };
        self.out.clear();
        append_ascii(base.slice(0, length), &mut self.out);
        let url = &mut self.url;
        url.is_http_family = from.is_http_family;
        url.scheme_end = from.scheme_end;
        if until >= Part::Port {
            url.user_start = from.user_start;
            url.user_end = from.user_end;
            url.password_end = from.password_end;
            url.host_end = from.host_end;
            url.port_length = from.port_length;
        }
        if until >= Part::PathAfterLastSlash {
            url.path_after_last_slash = from.path_after_last_slash;
        }
        if until >= Part::Path {
            url.path_end = from.path_end;
        }
        if until >= Part::Query {
            url.query_end = from.query_end;
        }
        let scheme = base.scheme();
        self.is_special = scheme != Scheme::NotSpecial;
        self.is_file |= scheme == Scheme::File;
        let path_start = self.url.port_end();
        if !self.is_special
            && (self.out.get(path_start..)).is_some_and(|path| path.starts_with(b"/./"))
        {
            self.out.drain(path_start + 1..path_start + 3);
            let url = &mut self.url;
            for offset in [
                &mut url.path_after_last_slash,
                &mut url.path_end,
                &mut url.query_end,
            ] {
                *offset = offset.saturating_sub(2);
            }
        }
    }

    /// The user, the password, the host and the port are empty, and the path starts at `start`.
    fn set_no_host(&mut self, start: u32) {
        self.url.user_start = start;
        self.url.user_end = start;
        self.url.password_end = start;
        self.url.host_end = start;
        self.url.port_length = 0;
    }

    /// There is no query, and the path is what there is.
    fn end_path(&mut self) {
        self.url.path_end = self.position();
        self.url.query_end = self.url.path_end;
    }

    /// As [`end_path`](Self::end_path), and nothing follows the last slash.
    fn end_without_segment(&mut self) {
        self.url.path_after_last_slash = self.position();
        self.end_path();
    }

    fn push_slash(&mut self) {
        self.out.push(b'/');
        self.url.path_after_last_slash = self.position();
    }

    /// The index of what ends the authority that starts at `start`, and that of the last `@` before it.
    fn scan_authority(&self, start: usize) -> (usize, Option<usize>) {
        let (mut index, mut last_at) = (start, None);
        loop {
            match unit(self.input, index) {
                SLASH | QUESTION_MARK | NUMBER_SIGN | END => return (index, last_at),
                BACKSLASH if self.is_special => return (index, last_at),
                it if it == u32::from(b'@') => last_at = Some(index),
                _ => {}
            }
            index += 1;
        }
    }

    fn end_of_file_host(&self, start: usize) -> usize {
        let mut index = start;
        while !starts_segment_end(unit(self.input, index)) {
            index += 1;
        }
        index
    }

    /// Copies up to the first code unit that is in `stop`, and returns its index.
    fn copy_until(&mut self, start: usize, stop: u16) -> usize {
        let rest = &self.input[start..];
        let length = (rest.iter())
            .take_while(|&&unit| !is_in(unit.into(), stop))
            .count();
        T::append_ascii(&rest[..length], &mut self.out);
        start + length
    }

    /// Writes the code point at `index`, and returns the index behind it.
    fn encode_at(&mut self, index: usize, set: u16) -> usize {
        let (code_point, length) = T::first_code_point(&self.input[index..]);
        push_encoded(&mut self.out, code_point, set);
        index + length
    }

    /// The index of the `:` behind the scheme, which has been written in lowercase.
    fn read_scheme(&mut self) -> Option<usize> {
        if !is_ascii_alphabetic(unit(self.input, 0)) {
            return None;
        }
        let mut index = 0;
        loop {
            match unit(self.input, index) {
                COLON => return Some(index),
                it if is_in_scheme(it) => self.out.push((it as u8).to_ascii_lowercase()),
                _ => {
                    self.out.clear();
                    return None;
                }
            }
            index = next(self.input, index);
        }
    }

    /// `colon` is the index of the `:` behind the scheme. Returns the index of what comes next.
    fn after_scheme(&mut self, colon: usize) -> Option<(State, usize)> {
        if self.out.len() > MAX_SCHEME_LENGTH {
            return None;
        }
        let scheme = Scheme::of(CodeUnits::U8(&self.out));
        self.url.scheme_end = self.position();
        self.url.is_http_family = matches!(&self.out[..], b"http" | b"https");
        let has_same_scheme =
            (self.base).is_some_and(|base| super::record::eq_ascii(base.protocol(), &self.out));
        self.out.push(b':');
        self.is_special = scheme != Scheme::NotSpecial;
        self.is_file = scheme == Scheme::File;
        match scheme {
            Scheme::File => Some((State::File, colon + 1)),
            Scheme::Special(_) if has_same_scheme => {
                Some((State::SpecialRelativeOrAuthority, colon + 1))
            }
            Scheme::Special(_) => Some((State::SpecialAuthoritySlashes, colon + 1)),
            Scheme::NotSpecial => {
                let slash = next(self.input, colon);
                if unit(self.input, slash) == SLASH {
                    self.out.push(b'/');
                    self.url.user_start = self.position();
                    return Some((State::PathOrAuthority, slash + 1));
                }
                self.set_no_host(self.position());
                self.url.path_after_last_slash = self.position();
                self.url.has_opaque_path = true;
                Some((State::OpaquePath, colon + 1))
            }
        }
    }

    fn parse(&mut self) -> Option<()> {
        let input = self.input;
        let (mut state, mut at) = match self.read_scheme() {
            Some(colon) => self.after_scheme(colon)?,
            None => (State::NoScheme, 0),
        };
        let mut authority = 0;
        loop {
            at = skip_tabs_and_newlines(input, at);
            if at >= input.len() {
                break;
            }
            let c = unit(input, at);
            match state {
                State::NoScheme => {
                    let base = self.base?;
                    if base.offsets.has_opaque_path {
                        if c != NUMBER_SIGN {
                            return None;
                        }
                        self.copy_base(base, Part::Query);
                        state = State::Fragment;
                        continue;
                    }
                    let scheme = base.scheme();
                    self.is_special = scheme != Scheme::NotSpecial;
                    state = match scheme {
                        Scheme::File => State::File,
                        _ => State::Relative,
                    };
                }
                State::SpecialRelativeOrAuthority => {
                    state = State::Relative;
                    if c == SLASH {
                        self.out.push(b'/');
                        at = next(input, at);
                        state = State::RelativeSlash;
                        if unit(input, at) == SLASH {
                            self.out.push(b'/');
                            at += 1;
                            state = State::SpecialAuthorityIgnoreSlashes;
                        }
                    }
                }
                State::PathOrAuthority => {
                    if c == SLASH {
                        self.out.push(b'/');
                        at = next(input, at);
                        self.url.user_start = self.position();
                        authority = at;
                        state = State::AuthorityOrHost;
                    } else {
                        self.set_no_host(self.position() - 1);
                        self.url.path_after_last_slash = self.position();
                        state = State::Path;
                    }
                }
                State::Relative => (state, at) = self.relative(at)?,
                State::RelativeSlash => {
                    let base = self.base?;
                    if c == SLASH || (c == BACKSLASH && self.is_special) {
                        at += 1;
                        self.copy_base(base, Part::Scheme);
                        self.out.extend_from_slice(b"://");
                        if self.is_special {
                            state = State::SpecialAuthorityIgnoreSlashes;
                        } else {
                            self.url.user_start = self.position();
                            authority = at;
                            state = State::AuthorityOrHost;
                        }
                    } else {
                        self.copy_base(base, Part::Port);
                        self.push_slash();
                        state = State::Path;
                    }
                }
                State::SpecialAuthoritySlashes => {
                    self.out.extend_from_slice(b"//");
                    for _ in 0..2 {
                        if matches!(unit(input, at), SLASH | BACKSLASH) {
                            at = next(input, at);
                        }
                    }
                    state = State::SpecialAuthorityIgnoreSlashes;
                }
                State::SpecialAuthorityIgnoreSlashes => {
                    if matches!(c, SLASH | BACKSLASH) {
                        at += 1;
                    } else {
                        self.url.user_start = self.position();
                        authority = at;
                        state = State::AuthorityOrHost;
                    }
                }
                State::AuthorityOrHost => {
                    let (end, last_at) = self.scan_authority(authority);
                    if let Some(last_at) = last_at {
                        self.write_credentials(&input[authority..last_at]);
                        at = next(input, last_at);
                        authority = at;
                        state = State::Host;
                        continue;
                    }
                    at = end;
                    if end == input.len() {
                        break;
                    }
                    self.url.user_end = self.position();
                    self.url.password_end = self.position();
                    if end == authority {
                        if self.is_special {
                            return None;
                        }
                        self.set_no_host(self.url.user_start);
                    } else {
                        self.write_host_and_port(&input[authority..end])?;
                        if self.is_special
                            && matches!(unit(input, end), QUESTION_MARK | NUMBER_SIGN)
                        {
                            self.out.push(b'/');
                        }
                    }
                    self.url.path_after_last_slash = self.position();
                    state = State::Path;
                }
                State::Host => {
                    let (end, _) = self.scan_authority(authority);
                    at = end;
                    if end == input.len() {
                        break;
                    }
                    self.write_host_and_port(&input[authority..end])?;
                    if matches!(unit(input, end), QUESTION_MARK | NUMBER_SIGN) {
                        self.out.push(b'/');
                    }
                    self.url.path_after_last_slash = self.position();
                    state = State::Path;
                }
                State::File => (state, at) = self.file(at),
                State::FileSlash => {
                    if matches!(c, SLASH | BACKSLASH) {
                        if let Some(base) = self.base_of_file() {
                            self.copy_base(base, Part::Scheme);
                            self.out.extend_from_slice(b":/");
                        }
                        self.out.push(b'/');
                        at = next(input, at);
                        self.set_no_host(self.position());
                        authority = at;
                        state = State::FileHost;
                    } else {
                        self.write_file_slashes();
                        if let Some((letter, end)) = windows_drive_letter(input, at) {
                            self.write_drive_letter(letter);
                            at = end;
                        } else {
                            self.copy_drive_letter_of_base();
                        }
                        state = State::Path;
                    }
                }
                State::FileHost => {
                    let end = self.end_of_file_host(authority);
                    at = end;
                    if end == input.len() {
                        break;
                    }
                    let drive = windows_drive_letter(input, authority);
                    if let Some((letter, _)) = drive {
                        self.push_slash();
                        self.write_drive_letter(letter);
                    }
                    if drive.is_none() && end != authority {
                        self.write_file_host(&input[authority..end])?;
                        state = State::PathStart;
                        continue;
                    }
                    if matches!(unit(input, end), QUESTION_MARK | NUMBER_SIGN) {
                        self.push_slash();
                        state = State::Path;
                    } else {
                        state = State::FilePathStart;
                    }
                }
                State::FilePathStart => {
                    self.push_slash();
                    at = next(input, at);
                    if let Some((letter, end)) = windows_drive_letter(input, at)
                        && self.out.len() == self.url.host_end as usize + 1
                    {
                        self.write_drive_letter(letter);
                        at = end;
                    }
                    state = State::Path;
                }
                State::PathStart => {
                    if !matches!(c, SLASH | BACKSLASH) {
                        self.out.push(b'/');
                    }
                    self.url.path_after_last_slash = self.position();
                    state = State::Path;
                }
                State::Path => (state, at) = self.path(at),
                State::OpaquePath => (state, at) = self.opaque_path(at),
                State::Query => {
                    let set = if self.is_special {
                        SPECIAL_QUERY
                    } else {
                        QUERY
                    };
                    at = self.copy_until(at, set);
                    if at == input.len() || is_tab_or_newline(unit(input, at)) {
                        continue;
                    }
                    if unit(input, at) == NUMBER_SIGN {
                        self.url.query_end = self.position();
                        state = State::Fragment;
                    } else {
                        at = self.encode_at(at, set);
                    }
                }
                State::Fragment => {
                    at = self.copy_until(at, FRAGMENT);
                    if at < input.len() && !is_tab_or_newline(unit(input, at)) {
                        at = self.encode_at(at, FRAGMENT);
                    }
                }
            }
        }
        self.finish(state, authority)
    }

    fn finish(&mut self, state: State, authority: usize) -> Option<()> {
        let rest = self.input.get(authority..).unwrap_or_default();
        match state {
            State::NoScheme
            | State::Relative
            | State::PathStart
            | State::SpecialAuthoritySlashes
            | State::SpecialAuthorityIgnoreSlashes => return None,
            State::SpecialRelativeOrAuthority => self.copy_base(self.base?, Part::Query),
            State::PathOrAuthority => {
                self.set_no_host(self.position() - 1);
                self.end_without_segment();
            }
            State::RelativeSlash => {
                self.copy_base(self.base?, Part::Port);
                self.push_slash();
                self.end_path();
            }
            State::AuthorityOrHost | State::Host => {
                if state == State::AuthorityOrHost {
                    self.url.user_end = self.position();
                    self.url.password_end = self.position();
                }
                if rest.is_empty() && state == State::AuthorityOrHost {
                    self.set_no_host(self.url.user_start);
                } else {
                    self.write_host_and_port(rest)?;
                    if self.is_special {
                        self.out.push(b'/');
                    }
                }
                self.end_without_segment();
            }
            State::File => match self.base_of_file() {
                Some(base) => self.copy_base(base, Part::Query),
                None => {
                    self.write_file_slashes();
                    self.end_path();
                }
            },
            State::FileSlash => {
                self.write_file_slashes();
                self.copy_drive_letter_of_base();
                self.end_path();
            }
            State::FileHost => {
                if let Some((letter, _)) = windows_drive_letter(self.input, authority) {
                    self.push_slash();
                    self.write_drive_letter(letter);
                    self.url.path_after_last_slash = self.position();
                } else {
                    if !rest.is_empty() {
                        self.write_file_host(rest)?;
                    }
                    self.push_slash();
                }
                self.end_path();
            }
            State::FilePathStart | State::Path | State::OpaquePath => self.end_path(),
            State::Query => self.url.query_end = self.position(),
            State::Fragment => {}
        }
        Some(())
    }

    fn relative(&mut self, at: usize) -> Option<(State, usize)> {
        let base = self.base?;
        Some(match unit(self.input, at) {
            SLASH => (State::RelativeSlash, at + 1),
            BACKSLASH if self.is_special => (State::RelativeSlash, at + 1),
            QUESTION_MARK => {
                self.copy_base(base, Part::Path);
                self.out.push(b'?');
                (State::Query, at + 1)
            }
            NUMBER_SIGN => {
                self.copy_base(base, Part::Query);
                (State::Fragment, at)
            }
            _ => {
                self.copy_base(base, Part::PathAfterLastSlash);
                let is_base_empty = length_of(base.host()) == 0 && length_of(base.path()) == 0;
                if self.out.last().is_some_and(|&last| last != b'/') || is_base_empty {
                    self.push_slash();
                }
                (State::Path, at)
            }
        })
    }

    fn file(&mut self, at: usize) -> (State, usize) {
        let base = self.base_of_file();
        match (unit(self.input, at), base) {
            (SLASH | BACKSLASH, _) => {
                self.out.push(b'/');
                (State::FileSlash, at + 1)
            }
            (QUESTION_MARK, Some(base)) => {
                self.copy_base(base, Part::Path);
                self.out.push(b'?');
                (State::Query, at + 1)
            }
            (NUMBER_SIGN, Some(base)) => {
                self.copy_base(base, Part::Query);
                (State::Fragment, at)
            }
            (QUESTION_MARK | NUMBER_SIGN, None) => {
                self.write_file_slashes();
                (State::Path, at)
            }
            (_, base) => {
                let drive = windows_drive_letter(self.input, at);
                let replaces_path = drive.is_some_and(|(_, end)| end < self.input.len());
                match base {
                    Some(base) if !replaces_path => self.copy_base(base, Part::PathAfterLastSlash),
                    _ => self.write_file_slashes(),
                }
                let Some((letter, end)) = drive else {
                    return (State::Path, at);
                };
                self.write_drive_letter(letter);
                (State::Path, end)
            }
        }
    }

    /// What comes before the first segment of the path of a `file:` URL that has no host of its own.
    fn write_file_slashes(&mut self) {
        match self.base_of_file() {
            Some(base) if length_of(base.host()) > 0 => self.copy_base(base, Part::Port),
            base => {
                match base {
                    Some(base) => self.copy_base(base, Part::Scheme),
                    None => self.out.truncate(self.url.scheme_end as usize),
                }
                self.out.extend_from_slice(b"://");
                self.set_no_host(self.position());
            }
        }
        self.push_slash();
    }

    /// It is the first segment of the path, whatever has been copied.
    fn write_drive_letter(&mut self, letter: u8) {
        let path_after_slash = self.url.port_end() + 1;
        if self.url.path_after_last_slash as usize > path_after_slash {
            self.out.truncate(path_after_slash);
            self.url.path_after_last_slash = self.position();
        }
        self.out.extend_from_slice(&[letter, b':']);
    }

    fn copy_drive_letter_of_base(&mut self) {
        let Some(base) = self.base_of_file() else {
            return;
        };
        let start = base.offsets.port_end() + 1;
        let drive = match base.slice(start, base.length()) {
            CodeUnits::U8(units) => windows_drive_letter(units, 0),
            CodeUnits::U16(units) => windows_drive_letter(units, 0),
        };
        if let Some((letter, _)) = drive {
            self.write_drive_letter(letter);
            self.push_slash();
        }
    }

    fn write_file_host(&mut self, host: &[T]) -> Option<()> {
        self.write_host_and_port(host)?;
        let start = self.url.password_end as usize;
        if self.out.get(start..) == Some(b"localhost") {
            self.out.truncate(start);
            self.url.host_end = self.position();
        }
        Some(())
    }

    /// It is ASCII behind the last slash. A drive letter stays.
    fn pop_path(&mut self) {
        let path_start = self.url.port_end();
        let end = self.url.path_after_last_slash as usize;
        if end > path_start + 1 {
            let mut start = end - 1;
            if self.out[start] == b'/' {
                start -= 1;
            }
            while start > path_start && self.out[start] != b'/' {
                start -= 1;
            }
            start += 1;
            let is_drive = self.is_file
                && start == path_start + 1
                && windows_drive_letter(&self.out[start..end], 0).is_some();
            if !is_drive {
                self.url.path_after_last_slash = start as u32;
            }
        }
        self.out.truncate(self.url.path_after_last_slash as usize);
    }

    fn path(&mut self, mut at: usize) -> (State, usize) {
        let input = self.input;
        loop {
            if self.out.last() == Some(&b'/') {
                let after_segment = match after_double_dot_segment(input, at) {
                    Some(end) => {
                        self.pop_path();
                        Some(end)
                    }
                    None => after_single_dot_segment(input, at),
                };
                if let Some(end) = after_segment {
                    at = end;
                    continue;
                }
            }
            at = self.copy_until(at, PATH_STOP);
            match unit(input, at) {
                BACKSLASH if !self.is_special => break,
                SLASH | BACKSLASH => {
                    self.push_slash();
                    at += 1;
                }
                _ => break,
            }
        }
        match unit(input, at) {
            QUESTION_MARK => {
                self.url.path_end = self.position();
                self.out.push(b'?');
                (State::Query, at + 1)
            }
            NUMBER_SIGN => {
                self.end_path();
                (State::Fragment, at)
            }
            it if it == END || is_tab_or_newline(it) => (State::Path, at),
            _ => (State::Path, self.encode_at(at, PATH)),
        }
    }

    fn opaque_path(&mut self, start: usize) -> (State, usize) {
        let at = self.copy_until(start, OPAQUE_PATH_STOP);
        match unit(self.input, at) {
            QUESTION_MARK => {
                self.url.path_end = self.position();
                self.out.push(b'?');
                (State::Query, at + 1)
            }
            NUMBER_SIGN => {
                self.end_path();
                (State::Fragment, at)
            }
            0x20 => {
                match unit(self.input, next(self.input, at)) {
                    QUESTION_MARK | NUMBER_SIGN => push_utf8_percent_encoded(&mut self.out, 0x20),
                    _ => self.out.push(b' '),
                }
                (State::OpaquePath, at + 1)
            }
            it if it == END || is_tab_or_newline(it) => (State::OpaquePath, at),
            _ => (State::OpaquePath, self.encode_at(at, CONTROL)),
        }
    }

    /// The user and the password, up to the last `@`, which is written if one of them is not empty.
    fn write_credentials(&mut self, units: &[T]) {
        let mut at = 0;
        let mut has_password = false;
        while at < units.len() {
            let (code_point, length) = T::first_code_point(&units[at..]);
            at = skip_tabs_and_newlines(units, at + length);
            if code_point == COLON && !has_password {
                has_password = true;
                self.url.user_end = self.position();
                if at < units.len() {
                    self.out.push(b':');
                }
            } else {
                push_encoded(&mut self.out, code_point, USERINFO);
            }
        }
        self.url.password_end = self.position();
        if !has_password {
            self.url.user_end = self.url.password_end;
        }
        if self.url.password_end > self.url.user_start {
            self.out.push(b'@');
        }
    }

    /// Without an authority, a path that starts with two slashes needs a `/.` in front of it.
    fn keep_path_from_being_a_host(&mut self) {
        let path_start = self.url.port_end();
        let is_like_host = !self.is_special
            && path_start == self.url.scheme_end as usize + 1
            && (self.out.get(path_start..)).is_some_and(|path| path.starts_with(b"//"));
        if is_like_host {
            self.out
                .splice(path_start + 1..path_start + 1, *b"./")
                .for_each(drop);
            self.url.path_after_last_slash += 2;
            self.url.path_end += 2;
            self.url.query_end += 2;
        }
    }
}

//! <https://url.spec.whatwg.org/#host-parsing>, with the results of `WTF::URLParser`.
//! Derived from WebKit's `URLParser.cpp`, Copyright (C) 2016-2024 Apple Inc. (BSD-2-Clause, LICENSE.md).

use std::io::Write as _;

use bun_core::strings::CodeUnits;

use super::code_points::{
    CONTROL, END, Unit, is_forbidden_in_domain, is_forbidden_in_host, is_tab_or_newline, next,
    percent_decode_from, push_encoded, skip_tabs_and_newlines, unit,
};
use super::parser::Parser;
use super::record::Scheme;

const COLON: u32 = b':' as u32;

/// `0000:0000:0000:0000:0000:0000:000.000.000.000`
const MAX_IPV6_LENGTH: usize = 45;

/// What comes after the last dot, but for one at the end.
fn last_label(host: &[u8]) -> &[u8] {
    let host = host.strip_suffix(b".").unwrap_or(host);
    let length = (host.iter().rev())
        .take_while(|&&unit| unit != b'.')
        .count();
    &host[host.len() - length..]
}

/// <https://url.spec.whatwg.org/#ends-in-a-number-checker>
fn ends_in_number(host: &[u8]) -> bool {
    let label = last_label(host);
    if !label.first().is_some_and(u8::is_ascii_digit) {
        return false;
    }
    match label {
        [b'0', b'x' | b'X', digits @ ..] => digits.iter().all(u8::is_ascii_hexdigit),
        _ => label.iter().all(u8::is_ascii_digit),
    }
}

#[derive(PartialEq, Eq, Debug)]
enum NoIpv4 {
    /// It has the form of an address, and a number that is too large.
    OutOfRange,
    /// It can be a domain.
    OtherForm,
}

/// <https://url.spec.whatwg.org/#concept-ipv4-parser>. As in WebKit, the digit that makes a number exceed 32 bits starts
/// another one, so `42949672950x` is out of range and no domain.
fn parse_ipv4(host: &[u8]) -> Result<u32, NoIpv4> {
    let (mut numbers, mut count, mut fits) = ([0u32; 4], 0, true);
    let mut rest = host;
    while let [first, ..] = rest {
        let number = match numbers.get_mut(count) {
            Some(number) if *first != b'.' => number,
            _ => return Err(NoIpv4::OtherForm),
        };
        count += 1;
        let radix;
        (rest, radix) = match rest {
            [b'0', b'x' | b'X', digits @ ..] => (digits, 16),
            [b'0', digits @ ..] => (digits, 8),
            digits => (digits, 10),
        };
        while let [unit, after @ ..] = rest
            && *unit != b'.'
        {
            let digit = char::from(*unit).to_digit(radix).ok_or(NoIpv4::OtherForm)?;
            let next = number
                .checked_mul(radix)
                .and_then(|it| it.checked_add(digit));
            let Some(next) = next else {
                fits = false;
                break;
            };
            *number = next;
            rest = after;
        }
        if let [b'.', after @ ..] = rest {
            if after.first() == Some(&b'.') {
                return Err(NoIpv4::OtherForm);
            }
            rest = after;
        }
    }
    let Some((&last, leading)) = numbers[..count].split_last() else {
        return Err(NoIpv4::OtherForm);
    };
    let bits = 8 * (4 - leading.len());
    if !fits || leading.iter().any(|&it| it > 255) || u64::from(last) >> bits != 0 {
        return Err(NoIpv4::OutOfRange);
    }
    let leading = (leading.iter().zip([24, 16, 8])).map(|(&number, shift)| number << shift);
    Ok(leading.sum::<u32>() | last)
}

/// The dotted form at the end of an IPv6 address: four decimal numbers without leading zeros.
fn parse_ipv4_in_ipv6(text: &[u8]) -> Option<u32> {
    let (mut rest, mut address) = (text, 0);
    for index in 0..4 {
        if index > 0 {
            rest = rest.strip_prefix(b".")?;
        }
        let length = rest.iter().take_while(|it| it.is_ascii_digit()).count();
        let (digits, after) = rest.split_at(length);
        if !matches!(digits, [_] | [b'1'..=b'9', _] | [b'1'..=b'9', _, _]) {
            return None;
        }
        let number = parse_ipv4_number_of_ipv6(digits)?;
        address = address << 8 | number;
        rest = after;
    }
    rest.is_empty().then_some(address)
}

fn parse_ipv4_number_of_ipv6(digits: &[u8]) -> Option<u32> {
    let number = (digits.iter()).fold(0, |number, &it| number * 10 + u32::from(it - b'0'));
    (number <= 255).then_some(number)
}

/// <https://url.spec.whatwg.org/#concept-ipv6-parser>, of what is between the brackets. As in WebKit, there may be a `:` at
/// the end if there is a `::`, and four pieces and an IPv4 address with a `::` are refused.
fn parse_ipv6(text: &[u8]) -> Option<[u16; 8]> {
    let mut address = [0; 8];
    let mut count = 0;
    let mut compress = None;
    let mut rest = text;
    if rest.first() == Some(&b':') {
        rest = rest.strip_prefix(b"::")?;
        compress = Some(0);
    } else if rest.is_empty() {
        return None;
    }
    while !rest.is_empty() {
        if count == 8 {
            return None;
        }
        if rest[0] == b':' {
            if compress.is_some() {
                return None;
            }
            compress = Some(count);
            rest = &rest[1..];
            continue;
        }
        if count <= 6
            && let Some(ipv4) = parse_ipv4_in_ipv6(rest)
        {
            if compress.is_some() && count == 4 {
                return None;
            }
            address[count] = (ipv4 >> 16) as u16;
            address[count + 1] = ipv4 as u16;
            count += 2;
            break;
        }
        let length = (rest.iter().take(4))
            .take_while(|it| it.is_ascii_hexdigit())
            .count();
        let (digits, after) = rest.split_at(length);
        address[count] = digits.iter().fold(0, |piece, &it| {
            piece << 4 | char::from(it).to_digit(16).unwrap_or_default() as u16
        });
        count += 1;
        rest = match after {
            [] => after,
            [b':', next @ ..] if count < 8 => next,
            _ => return None,
        };
    }
    match compress {
        Some(start) if count < 8 => {
            address[start..].rotate_right(8 - count);
            Some(address)
        }
        None if count == 8 => Some(address),
        _ => None,
    }
}

/// The first of the longest runs of two or more zeros.
fn longest_zero_run(address: &[u16; 8]) -> core::ops::Range<usize> {
    let mut longest = 0..0;
    let mut start = 0;
    while start < address.len() {
        let length = address[start..].iter().take_while(|&&it| it == 0).count();
        if length > 1 && length > longest.len() {
            longest = start..start + length;
        }
        start += length + 1;
    }
    longest
}

/// <https://url.spec.whatwg.org/#concept-ipv6-serializer>
fn write_ipv6(out: &mut Vec<u8>, address: [u16; 8]) {
    let zeros = longest_zero_run(&address);
    out.push(b'[');
    let mut needs_colon = false;
    for (index, piece) in address.into_iter().enumerate() {
        if zeros.contains(&index) {
            if index == zeros.start {
                out.extend_from_slice(b"::");
            }
            needs_colon = false;
            continue;
        }
        let colon = if needs_colon { ":" } else { "" };
        let _ = write!(out, "{colon}{piece:x}");
        needs_colon = true;
    }
    out.push(b']');
}

fn write_ipv4(out: &mut Vec<u8>, address: u32) {
    let [a, b, c, d] = address.to_be_bytes();
    let _ = write!(out, "{a}.{b}.{c}.{d}");
}

fn index_of_colon<T: Unit>(units: &[T]) -> usize {
    (units.iter())
        .take_while(|&&unit| unit.into() != COLON)
        .count()
}

impl<T: Unit> Parser<'_, T> {
    /// `None` is failure.
    pub(super) fn write_host_and_port(&mut self, units: &[T]) -> Option<()> {
        const BRACKET: u32 = b'[' as u32;
        let host_length = match unit(units, 0) {
            END | COLON => return None,
            BRACKET => {
                let end = self.write_bracketed_host(units)?;
                if end < units.len() && unit(units, end) != COLON {
                    return None;
                }
                end
            }
            _ => {
                let length = index_of_colon(units);
                if self.is_special {
                    self.write_domain(&units[..length])?;
                } else {
                    self.write_opaque_host(&units[..length])?;
                }
                length
            }
        };
        self.url.host_end = self.position();
        self.url.port_length = 0;
        match units.get(host_length + 1..) {
            Some(port) => self.write_port(port),
            None => Some(()),
        }
    }

    /// Returns the index behind the `]`.
    fn write_bracketed_host(&mut self, units: &[T]) -> Option<usize> {
        let (mut address, mut length, mut index) = ([0; MAX_IPV6_LENGTH], 0, 1);
        loop {
            match u8::try_from(unit(units, index)).ok()? {
                b']' => break,
                it if is_tab_or_newline(it.into()) => {}
                it => {
                    *address.get_mut(length)? = it;
                    length += 1;
                }
            }
            index += 1;
        }
        write_ipv6(&mut self.out, parse_ipv6(&address[..length])?);
        Some(next(units, index))
    }

    /// <https://url.spec.whatwg.org/#concept-opaque-host-parser>
    fn write_opaque_host(&mut self, units: &[T]) -> Option<()> {
        let mut index = skip_tabs_and_newlines(units, 0);
        while index < units.len() {
            let (code_point, length) = T::first_code_point(&units[index..]);
            if is_forbidden_in_host(code_point) {
                return None;
            }
            push_encoded(&mut self.out, code_point, CONTROL);
            index = skip_tabs_and_newlines(units, index + length);
        }
        Some(())
    }

    /// The host of a special URL that is not between brackets.
    fn write_domain(&mut self, units: &[T]) -> Option<()> {
        let start = self.out.len();
        let mut has_percent = false;
        let mut index = 0;
        while index < units.len() {
            let (code_point, length) = T::first_code_point(&units[index..]);
            index += length;
            if is_tab_or_newline(code_point) {
                continue;
            }
            has_percent |= code_point == u32::from(b'%');
            let character = char::from_u32(code_point)?;
            (self.out).extend_from_slice(character.encode_utf8(&mut [0; 4]).as_bytes());
        }
        if has_percent {
            percent_decode_from(&mut self.out, start);
        }
        if self.out[start..].is_ascii() {
            self.out[start..].make_ascii_lowercase();
        } else {
            let name = core::str::from_utf8(&self.out[start..]).ok()?;
            let name: Vec<u16> = name.encode_utf16().collect();
            let ascii = (self.domain_to_ascii)(&name)?;
            self.out.truncate(start);
            self.out.extend_from_slice(&ascii);
        }
        let host = &self.out[start..];
        if host.iter().any(|&unit| is_forbidden_in_domain(unit)) {
            return None;
        }
        if last_label(host).first().is_some_and(u8::is_ascii_digit) {
            match parse_ipv4(host) {
                Ok(address) => {
                    self.out.truncate(start);
                    write_ipv4(&mut self.out, address);
                }
                Err(NoIpv4::OtherForm) if !ends_in_number(host) => {}
                Err(_) => return None,
            }
        }
        Some(())
    }

    /// <https://url.spec.whatwg.org/#port-state>. The default port of the scheme is not written.
    fn write_port(&mut self, units: &[T]) -> Option<()> {
        if self.is_file {
            return None;
        }
        let mut port = None;
        for &unit in units {
            let unit = unit.into();
            if is_tab_or_newline(unit) {
                continue;
            }
            let digit = u16::try_from(char::from_u32(unit)?.to_digit(10)?).ok()?;
            let shifted = port.unwrap_or(0u16).checked_mul(10)?;
            port = Some(shifted.checked_add(digit)?);
        }
        let scheme = Scheme::of(CodeUnits::U8(&self.out[..self.url.scheme_end as usize]));
        let is_default = matches!((scheme, port), (Scheme::Special(it), Some(port)) if it == port);
        if let Some(port) = port
            && !is_default
        {
            let _ = write!(self.out, ":{port}");
            self.url.port_length = (self.position() - self.url.host_end) as u8;
        }
        Some(())
    }
}

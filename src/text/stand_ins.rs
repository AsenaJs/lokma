//! Plain loops in place of the kernels of `highway_strings.cpp`, which the test binary does not
//! link.

use crate::ansi::{consume_ansi, is_escape, is_escape_or_st};
use crate::width::code_point_width;

/// The slice that a kernel is given as a pointer and a length. Each stand-in passes on what
/// `bun_highway` got from one slice, which outlives the call.
unsafe fn slice<'a, T>(pointer: *const T, len: usize) -> &'a [T] {
    unsafe { core::slice::from_raw_parts(pointer, len) }
}

fn index_of<T: Copy + Into<u32>>(units: &[T], is_wanted: impl Fn(u32) -> bool) -> usize {
    units
        .iter()
        .position(|&unit| is_wanted(unit.into()))
        .unwrap_or(units.len())
}

fn latin1_width(input: &[u8]) -> usize {
    input
        .iter()
        .map(|&byte| usize::from(code_point_width(u32::from(byte), false)))
        .sum()
}

fn is_html_metacharacter(unit: u32) -> bool {
    matches!(unit, 0x22 | 0x26 | 0x27 | 0x3C | 0x3E)
}

fn extra_len(unit: u32) -> usize {
    match unit {
        0x26 => 4,
        0x3C | 0x3E => 3,
        0x22 | 0x27 => 5,
        _ => 0,
    }
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_visible_latin1_width(input: *const u8, len: usize) -> usize {
    latin1_width(unsafe { slice(input, len) })
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_visible_latin1_width_exclude_ansi(
    input: *const u8,
    len: usize,
) -> usize {
    let input = unsafe { slice(input, len) };
    let mut at = 0;
    let mut width = 0;
    while at < input.len() {
        if is_escape(u32::from(input[at])) {
            at = consume_ansi::<false, u8>(input, at);
            continue;
        }
        width += latin1_width(&input[at..=at]);
        at += 1;
    }
    width
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_visible_utf16_width(
    _input: *const u16,
    _len: usize,
    width: *mut usize,
) -> usize {
    unsafe { width.write(0) };
    0
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_count_printable_ascii16(input: *const u16, len: usize) -> usize {
    unsafe { slice(input, len) }
        .iter()
        .filter(|&&unit| (0x20..0x7F).contains(&unit))
        .count()
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_first_non_ascii16(input: *const u16, len: usize) -> usize {
    index_of(unsafe { slice(input, len) }, |unit| unit > 0x7F)
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_first_non_ascii8(input: *const u8, len: usize) -> usize {
    index_of(unsafe { slice(input, len) }, |unit| unit > 0x7F)
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_index_of_any_char(
    text: *const u8,
    len: usize,
    chars: *const u8,
    chars_len: usize,
) -> usize {
    let chars = unsafe { slice(chars, chars_len) };
    index_of(unsafe { slice(text, len) }, |unit| {
        chars.iter().any(|&wanted| u32::from(wanted) == unit)
    })
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_index_of_escape_char8(input: *const u8, len: usize) -> usize {
    index_of(unsafe { slice(input, len) }, is_escape_or_st)
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_index_of_escape_char16(input: *const u16, len: usize) -> usize {
    index_of(unsafe { slice(input, len) }, is_escape_or_st)
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_index_of_html_escape_char8(text: *const u8, len: usize) -> usize {
    index_of(unsafe { slice(text, len) }, is_html_metacharacter)
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_index_of_html_escape_char16(text: *const u16, len: usize) -> usize {
    index_of(unsafe { slice(text, len) }, is_html_metacharacter)
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_html_escape_extra_len8(text: *const u8, len: usize) -> usize {
    unsafe { slice(text, len) }
        .iter()
        .map(|&unit| extra_len(u32::from(unit)))
        .sum()
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_html_escape_extra_len16(text: *const u16, len: usize) -> usize {
    unsafe { slice(text, len) }
        .iter()
        .map(|&unit| extra_len(u32::from(unit)))
        .sum()
}

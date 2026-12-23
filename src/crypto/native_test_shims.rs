//! What Bun's C++ gives this crate, for the test binary alone. Never compiled into a build.
//!
//! The strings of the tests are static, so nothing hashes or frees one. Each function reads and writes the lengths that
//! its caller passes, which is why its `unsafe` blocks are sound.

use core::ffi::c_int;

use bun_simdutf_sys::simdutf::{SIMDUTFResult, Status};

const STANDARD: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
const URL_SAFE: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

unsafe fn input<'a, T>(start: *const T, len: usize) -> &'a [T] {
    match len {
        0 => &[],
        _ => unsafe { core::slice::from_raw_parts(start, len) },
    }
}

/// Zeroes the memory first, which can be the unused capacity of a vector.
unsafe fn output<'a>(start: *mut u8, len: usize) -> &'a mut [u8] {
    match len {
        0 => &mut [],
        _ => unsafe {
            start.write_bytes(0, len);
            core::slice::from_raw_parts_mut(start, len)
        },
    }
}

#[unsafe(no_mangle)]
unsafe extern "C" fn highway_copy_u16_to_u8(units: *const u16, count: usize, out: *mut u8) {
    let (units, out) = unsafe { (input(units, count), output(out, count)) };
    for (&unit, byte) in units.iter().zip(out) {
        *byte = unit as u8;
    }
}

#[unsafe(no_mangle)]
unsafe extern "C" fn simdutf__validate_ascii(start: *const u8, len: usize) -> bool {
    unsafe { input(start, len) }.is_ascii()
}

#[unsafe(no_mangle)]
extern "C" fn simdutf__base64_length_from_binary(len: usize, is_urlsafe: c_int) -> usize {
    match is_urlsafe {
        0 => len.div_ceil(3) * 4,
        _ => (len * 4).div_ceil(3),
    }
}

#[unsafe(no_mangle)]
unsafe extern "C" fn simdutf__base64_encode(
    start: *const u8,
    len: usize,
    out: *mut u8,
    is_urlsafe: c_int,
) -> usize {
    let written = simdutf__base64_length_from_binary(len, is_urlsafe);
    let (bytes, out) = unsafe { (input(start, len), output(out, written)) };
    let alphabet = if is_urlsafe == 0 { STANDARD } else { URL_SAFE };
    let (mut bits, mut pending, mut at) = (0u32, 0, 0);
    for &byte in bytes {
        bits = bits << 8 | u32::from(byte);
        pending += 8;
        while pending >= 6 {
            pending -= 6;
            out[at] = alphabet[(bits >> pending) as usize & 63];
            at += 1;
        }
    }
    if pending > 0 {
        out[at] = alphabet[(bits << (6 - pending)) as usize & 63];
        at += 1;
    }
    out[at..].fill(b'=');
    written
}

/// The bytes that `digits` stand for, or `None` if one is left over.
fn pack(digits: impl Iterator<Item = u32>, out: &mut [u8]) -> Option<usize> {
    let (mut bits, mut pending, mut at, mut count) = (0u32, 0, 0, 0);
    for digit in digits {
        bits = bits << 6 | digit;
        pending += 6;
        count += 1;
        if pending >= 8 {
            pending -= 8;
            *out.get_mut(at)? = (bits >> pending) as u8;
            at += 1;
        }
    }
    (count % 4 != 1).then_some(at)
}

fn digit_of(alphabet: &[u8; 64], byte: u8) -> Option<u32> {
    Some(alphabet.iter().position(|&it| it == byte)? as u32)
}

/// `out_len` becomes the number of bytes that were written.
fn outcome(written: Option<usize>, out_len: &mut usize) -> SIMDUTFResult {
    match written {
        Some(count) => {
            *out_len = count;
            SIMDUTFResult {
                status: Status::SUCCESS,
                count,
            }
        }
        None => SIMDUTFResult {
            status: Status::INVALID_BASE64_CHARACTER,
            count: 0,
        },
    }
}

/// One alphabet, white space anywhere and padding at the end.
#[unsafe(no_mangle)]
unsafe extern "C" fn simdutf__base64_decode_from_binary(
    start: *const u8,
    len: usize,
    out: *mut u8,
    out_len: &mut usize,
    is_urlsafe: c_int,
) -> SIMDUTFResult {
    let (text, out) = unsafe { (input(start, len), output(out, *out_len)) };
    let alphabet = if is_urlsafe == 0 { STANDARD } else { URL_SAFE };
    let mut text: Vec<u8> = text.to_vec();
    text.retain(|byte| !byte.is_ascii_whitespace());
    let padding = text.iter().rev().take_while(|&&byte| byte == b'=').count();
    if padding > 2 || (padding > 0 && text.len() % 4 != 0) {
        return outcome(None, out_len);
    }
    text.truncate(text.len() - padding);
    let digits: Option<Vec<u32>> = text.iter().map(|&it| digit_of(alphabet, it)).collect();
    outcome(
        digits.and_then(|digits| pack(digits.into_iter(), out)),
        out_len,
    )
}

/// Both alphabets, anything else is skipped, up to the first `=`.
#[unsafe(no_mangle)]
unsafe extern "C" fn simdutf__base64_decode_from_binary_lenient(
    start: *const u8,
    len: usize,
    out: *mut u8,
    out_len: &mut usize,
) -> SIMDUTFResult {
    let (text, out) = unsafe { (input(start, len), output(out, *out_len)) };
    let digits = (text.iter().take_while(|&&byte| byte != b'='))
        .filter_map(|&byte| digit_of(STANDARD, byte).or_else(|| digit_of(URL_SAFE, byte)));
    let mut written = 0;
    let (mut bits, mut pending) = (0u32, 0);
    for digit in digits {
        bits = bits << 6 | digit;
        pending += 6;
        if pending >= 8 {
            pending -= 8;
            let Some(byte) = out.get_mut(written) else {
                return outcome(None, out_len);
            };
            *byte = (bits >> pending) as u8;
            written += 1;
        }
    }
    outcome(Some(written), out_len)
}

#[unsafe(no_mangle)]
extern "C" fn WTFStringImpl__hash(_: *const u8) -> u32 {
    panic!("the strings of the tests are never hashed")
}

#[unsafe(no_mangle)]
extern "C" fn Bun__WTFStringImpl__destroy(_: *const u8) {
    panic!("the strings of the tests are never freed")
}

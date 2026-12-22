//! The parts of `Buffer` and `StringDecoder` that are arithmetic on bytes and offsets. Nothing here
//! knows about a JavaScript engine.

mod decoder;
mod number;
mod search;

pub use decoder::{Part, Parts, StringDecoder};
pub use number::{int_range, is_in_int_range, read_int, to_int32, to_uint32, write_int};
pub use search::{SearchRange, search_range, search_window};

/// `buf.slice(offset)`: where `offset`, which counts from the end if negative, is in `length` bytes.
pub fn adjust_slice_offset(offset: f64, length: usize) -> usize {
    if offset.is_nan() {
        return 0;
    }
    let offset = offset.trunc();
    if offset < 0.0 {
        let adjusted = offset + length as f64;
        if adjusted > 0.0 { adjusted as usize } else { 0 }
    } else if offset < length as f64 {
        offset as usize
    } else {
        length
    }
}

/// Node coerces each offset of `buf.copy()` with `NumberIsInteger(n) ? n : toInteger(n, 0)`.
/// `was_number` says whether the argument was a number before `ToNumber`.
pub fn copy_offset(number: f64, was_number: bool) -> f64 {
    const MAX_SAFE_INTEGER: f64 = 9_007_199_254_740_991.0;
    if was_number && number.is_finite() && number.trunc() == number {
        return number;
    }
    if number.is_nan() || number < -MAX_SAFE_INTEGER || number > MAX_SAFE_INTEGER {
        return 0.0;
    }
    number.floor()
}

/// Repeats the first `seed` bytes of `destination` until it is full.
pub fn repeat_prefix(destination: &mut [u8], seed: usize) {
    let total = destination.len();
    let mut filled = seed.min(total);
    if filled == 0 {
        return;
    }
    while filled < total {
        let chunk = filled.min(total - filled);
        destination.copy_within(..chunk, filled);
        filled += chunk;
    }
}

/// The start of what `buf.inspect()` returns: `<Buffer`, the first `max` bytes in hex and how many
/// are left out. The properties of the object and the `>` follow.
pub fn inspect_bytes(data: &[u8], max: f64) -> Vec<u8> {
    const DIGITS: &[u8; 16] = b"0123456789abcdef";
    let shown = max.min(data.len() as f64) as usize;
    let mut out = Vec::with_capacity(8 + shown * 3 + 32);
    out.extend_from_slice(b"<Buffer");
    for &byte in &data[..shown] {
        out.push(b' ');
        out.push(DIGITS[usize::from(byte >> 4)]);
        out.push(DIGITS[usize::from(byte & 15)]);
    }
    if data.len() as f64 > max {
        let remaining = data.len() as f64 - max;
        out.extend_from_slice(format!(" ... {remaining} more byte").as_bytes());
        if remaining > 1.0 {
            out.push(b's');
        }
    }
    out
}

#[cfg(test)]
mod tests;

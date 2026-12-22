//! ECMAScript's conversions between numbers and strings.
//!
//! | JavaScript | here |
//! | --- | --- |
//! | `Number(text)`, `+text` | [`bun_core::fmt::js_string_to_number`] |
//! | `parseInt(text, radix)`, `parseFloat(text)` | [`parse_int`], [`parse_float`] |
//! | `n.toFixed(digits)`, `n.toExponential(digits)`, `n.toPrecision(precision)` | [`bun_core::fmt::FormatDouble`]: `to_fixed`, `to_exponential`, `to_precision` |
//! | `n.toString(radix)` | [`to_radix_string`] |
//! | `n \| 0`, `n >>> 0` | [`to_int32`], [`to_uint32`] |
//! | `String(n)` | [`number_to_string`](crate::utils::text::number_to_string) |

use crate::utils::text::number_to_string;

pub use bun_core::js_number::{parse_float, parse_int};

/// `n | 0`: `ToInt32`.
pub fn to_int32(n: f64) -> i32 {
    to_uint32(n) as i32
}

/// `n >>> 0`: `ToUint32`.
pub fn to_uint32(n: f64) -> u32 {
    if !n.is_finite() {
        return 0;
    }
    n.trunc().rem_euclid(4_294_967_296.0) as u32
}

/// `n.toString(radix)` for `radix` in `2..=36`, otherwise in base 10. The specification doesn't fix the digits for a
/// radix other than 10. This is the algorithm of V8, which ESLint runs on. JavaScriptCore prints different digits for
/// one number in four.
pub fn to_radix_string(n: f64, radix: u32) -> Vec<u8> {
    const DIGITS: &[u8; 36] = b"0123456789abcdefghijklmnopqrstuvwxyz";
    if radix == 10 || !(2..=36).contains(&radix) || !n.is_finite() {
        return number_to_string(n);
    }
    let base = f64::from(radix);
    let value = n.abs();
    let mut integer = value.floor();
    let mut fraction = value - integer;
    // Half the distance to the next number. Digits beyond it carry no information.
    let mut delta = (0.5 * (value.next_up() - value)).max(5e-324);
    let mut fraction_digits: Vec<u8> = Vec::new();
    if fraction >= delta {
        loop {
            fraction *= base;
            delta *= base;
            let digit = fraction as u8;
            fraction_digits.push(digit);
            fraction -= f64::from(digit);
            if (fraction > 0.5 || (fraction == 0.5 && digit & 1 == 1)) && fraction + delta > 1.0 {
                // Round up and propagate the carry.
                loop {
                    match fraction_digits.pop() {
                        None => {
                            integer += 1.0;
                            break;
                        }
                        Some(digit) if u32::from(digit) + 1 < radix => {
                            fraction_digits.push(digit + 1);
                            break;
                        }
                        Some(_) => {}
                    }
                }
                break;
            }
            if fraction < delta {
                break;
            }
        }
    }
    // Least significant digit first.
    let mut digits: Vec<u8> = Vec::new();
    while integer / base >= 9_007_199_254_740_992.0 {
        integer /= base;
        digits.push(b'0');
    }
    loop {
        let remainder = integer % base;
        digits.push(DIGITS[remainder as usize % 36]);
        integer = (integer - remainder) / base;
        if integer <= 0.0 {
            break;
        }
    }
    if n < 0.0 {
        digits.push(b'-');
    }
    digits.reverse();
    if !fraction_digits.is_empty() {
        digits.push(b'.');
        digits.extend(
            fraction_digits
                .iter()
                .map(|&digit| DIGITS[usize::from(digit) % 36]),
        );
    }
    digits
}

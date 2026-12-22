//! The conversions between numbers and text that JavaScript defines: `Number::toString`,
//! `toFixed`, `toPrecision`, `toExponential`, and the reading of a decimal number at the start
//! of a text.

use core::fmt::Write;

/// Holds the longest result: a sign, 21 digits, a point and 100 digits.
pub const BUFFER_LEN: usize = 124;

/// The most that `toFixed`, `toPrecision` and `toExponential` are asked for.
const MAX_DIGITS: u32 = 100;

/// More digits than the exact decimal expansion of any `f64` has after its first digit.
const EXACT_SIGNIFICANT: usize = 770;

/// More digits than the exact decimal expansion of any `f64` has after its point.
const EXACT_FRACTION: usize = 1080;

/// Digits formatted beyond the ones that are kept, to decide how to round.
const GUARD_DIGITS: usize = 30;

struct Text<'a> {
    bytes: &'a mut [u8],
    len: usize,
}

impl<'a> Text<'a> {
    fn new(bytes: &'a mut [u8]) -> Self {
        Text { bytes, len: 0 }
    }

    fn push(&mut self, byte: u8) {
        if let Some(slot) = self.bytes.get_mut(self.len) {
            *slot = byte;
            self.len += 1;
        }
    }

    fn extend(&mut self, bytes: &[u8]) {
        for &byte in bytes {
            self.push(byte);
        }
    }

    fn zeros(&mut self, count: usize) {
        for _ in 0..count {
            self.push(b'0');
        }
    }

    fn finish(self) -> &'a [u8] {
        let Text { bytes, len } = self;
        &bytes[..len]
    }
}

impl Write for Text<'_> {
    fn write_str(&mut self, s: &str) -> core::fmt::Result {
        if s.len() > self.bytes.len() - self.len {
            return Err(core::fmt::Error);
        }
        self.extend(s.as_bytes());
        Ok(())
    }
}

/// `0.d × 10^(exponent + 1)`: the digits of a number that is not negative, and the power of ten of
/// the first one.
struct Decimal {
    digits: [u8; EXACT_SIGNIFICANT + 8],
    len: usize,
    exponent: i32,
}

impl Decimal {
    fn zero(len: usize) -> Decimal {
        Decimal {
            digits: [b'0'; EXACT_SIGNIFICANT + 8],
            len,
            exponent: 0,
        }
    }

    fn digits(&self) -> &[u8] {
        &self.digits[..self.len]
    }

    /// What `{:e}` or `{:.*e}` makes of `number`.
    fn format(number: f64, precision: Option<usize>) -> Decimal {
        let mut scratch = [0u8; EXACT_SIGNIFICANT + 24];
        let mut text = Text::new(&mut scratch);
        let written = match precision {
            None => write!(text, "{number:e}"),
            Some(precision) => write!(text, "{number:.precision$e}"),
        };
        debug_assert!(written.is_ok());
        let mut decimal = Decimal::zero(0);
        let mut negative_exponent = false;
        let mut in_exponent = false;
        for &byte in text.finish() {
            match byte {
                b'e' => in_exponent = true,
                b'-' => negative_exponent = true,
                b'0'..=b'9' if in_exponent => {
                    decimal.exponent = decimal.exponent * 10 + i32::from(byte - b'0');
                }
                b'0'..=b'9' => {
                    decimal.digits[decimal.len] = byte;
                    decimal.len += 1;
                }
                _ => {}
            }
        }
        if negative_exponent {
            decimal.exponent = -decimal.exponent;
        }
        decimal
    }

    /// Whether these are the digits of `number`, that is, whether reading them gives it back.
    fn reads_as(&self, number: f64) -> bool {
        let mut scratch = [0u8; 48];
        let mut text = Text::new(&mut scratch);
        let power = self.exponent + 1 - i32::try_from(self.len).unwrap_or(i32::MAX);
        text.extend(self.digits());
        if write!(text, "e{power}").is_err() {
            return false;
        }
        core::str::from_utf8(text.finish())
            .ok()
            .and_then(|text| text.parse::<f64>().ok())
            == Some(number)
    }

    /// The fewest digits that read as `number`: of those the closest, and of two equally close the
    /// one that ends in an even digit.
    fn shortest(number: f64) -> Decimal {
        let shortest = Decimal::format(number, None);
        let closest = Decimal::format(number, Some(shortest.len - 1));
        if closest.digits() != shortest.digits() && closest.reads_as(number) {
            closest
        } else {
            shortest
        }
    }

    /// `significant` digits of `number`, a tie rounded up.
    fn rounded(number: f64, significant: usize) -> Decimal {
        let mut decimal = Decimal::format(number, Some(significant - 1 + GUARD_DIGITS));
        if is_tie_or_close(&decimal.digits()[significant..]) {
            decimal = Decimal::format(number, Some(EXACT_SIGNIFICANT));
        }
        let round_up = decimal.digits[significant] >= b'5';
        decimal.len = significant;
        if round_up && increment(&mut decimal.digits[..significant]) {
            decimal.digits[0] = b'1';
            decimal.exponent += 1;
        }
        decimal
    }
}

fn is_tie_or_close(dropped: &[u8]) -> bool {
    matches!(dropped, [b'5', rest @ ..] if rest.iter().all(|&digit| digit == b'0'))
}

/// Adds one to the last digit. `true` if that carried out of the first one, which leaves zeros.
fn increment(digits: &mut [u8]) -> bool {
    for digit in digits.iter_mut().rev() {
        match *digit {
            b'9' => *digit = b'0',
            b'.' => {}
            _ => {
                *digit += 1;
                return false;
            }
        }
    }
    true
}

fn push_scientific(text: &mut Text<'_>, digits: &[u8], exponent: i32) {
    text.push(digits[0]);
    if digits.len() > 1 {
        text.push(b'.');
        text.extend(&digits[1..]);
    }
    text.push(b'e');
    text.push(if exponent < 0 { b'-' } else { b'+' });
    let written = write!(text, "{}", exponent.unsigned_abs());
    debug_assert!(written.is_ok());
}

/// `String(number)`.
pub fn to_string(buffer: &mut [u8; BUFFER_LEN], number: f64) -> &[u8] {
    let mut text = Text::new(buffer);
    if number.is_nan() {
        text.extend(b"NaN");
        return text.finish();
    }
    if number < 0.0 {
        text.push(b'-');
    }
    let number = number.abs();
    if number.is_infinite() {
        text.extend(b"Infinity");
    } else if number == number.trunc() && number < 9_007_199_254_740_992.0 {
        let written = write!(text, "{}", number as u64);
        debug_assert!(written.is_ok());
    } else {
        let decimal = Decimal::shortest(number);
        let digits = decimal.digits();
        let count = digits.len() as i32;
        let point = decimal.exponent + 1;
        if count <= point && point <= 21 {
            text.extend(digits);
            text.zeros((point - count) as usize);
        } else if 0 < point && point <= 21 {
            let (whole, fraction) = digits.split_at(point as usize);
            text.extend(whole);
            text.push(b'.');
            text.extend(fraction);
        } else if -6 < point && point <= 0 {
            text.extend(b"0.");
            text.zeros(point.unsigned_abs() as usize);
            text.extend(digits);
        } else {
            push_scientific(&mut text, digits, decimal.exponent);
        }
    }
    text.finish()
}

/// `number.toFixed(fraction_digits)`. More than 100 digits are 100.
pub fn to_fixed(buffer: &mut [u8; BUFFER_LEN], number: f64, fraction_digits: u32) -> &[u8] {
    if number.is_nan() || number.abs() >= 1e21 {
        return to_string(buffer, number);
    }
    let places = fraction_digits.min(MAX_DIGITS) as usize;
    let magnitude = number.abs();
    let mut scratch = [0u8; EXACT_FRACTION + 32];
    let mut length = format_fixed(&mut scratch, magnitude, places + GUARD_DIGITS);
    if is_tie_or_close(&scratch[length - GUARD_DIGITS..length]) {
        length = format_fixed(&mut scratch, magnitude, EXACT_FRACTION);
    }
    let point = length - fraction_len(&scratch[..length]) - 1;
    let first_dropped = point + 1 + places;
    let round_up = scratch[first_dropped] >= b'5';
    let kept = if places == 0 { point } else { first_dropped };

    let mut text = Text::new(buffer);
    if number < 0.0 {
        text.push(b'-');
    }
    if round_up && increment(&mut scratch[..kept]) {
        text.push(b'1');
    }
    text.extend(&scratch[..kept]);
    text.finish()
}

fn format_fixed(scratch: &mut [u8], number: f64, places: usize) -> usize {
    let mut text = Text::new(scratch);
    let written = write!(text, "{number:.places$}");
    debug_assert!(written.is_ok());
    text.len
}

fn fraction_len(fixed: &[u8]) -> usize {
    fixed
        .iter()
        .rev()
        .take_while(|c| c.is_ascii_digit())
        .count()
}

/// `number.toPrecision(precision)`, for a precision from 1 to 100.
pub fn to_precision(buffer: &mut [u8; BUFFER_LEN], number: f64, precision: u32) -> &[u8] {
    if !number.is_finite() {
        return to_string(buffer, number);
    }
    let precision = precision.clamp(1, MAX_DIGITS) as usize;
    let decimal = if number == 0.0 {
        Decimal::zero(precision)
    } else {
        Decimal::rounded(number.abs(), precision)
    };
    let digits = decimal.digits();
    let exponent = decimal.exponent;
    let mut text = Text::new(buffer);
    if number < 0.0 {
        text.push(b'-');
    }
    if exponent < -6 || exponent >= precision as i32 {
        push_scientific(&mut text, digits, exponent);
    } else if exponent >= 0 {
        let (whole, fraction) = digits.split_at(exponent as usize + 1);
        text.extend(whole);
        if !fraction.is_empty() {
            text.push(b'.');
            text.extend(fraction);
        }
    } else {
        text.extend(b"0.");
        text.zeros(exponent.unsigned_abs() as usize - 1);
        text.extend(digits);
    }
    text.finish()
}

/// `number.toExponential(fraction_digits)`. `None`: as many digits as it takes. More than 100 are
/// 100.
pub fn to_exponential(
    buffer: &mut [u8; BUFFER_LEN],
    number: f64,
    fraction_digits: Option<u32>,
) -> &[u8] {
    if !number.is_finite() {
        return to_string(buffer, number);
    }
    let significant = fraction_digits.map(|it| it.min(MAX_DIGITS) as usize + 1);
    let decimal = match significant {
        _ if number == 0.0 => Decimal::zero(significant.unwrap_or(1)),
        Some(significant) => Decimal::rounded(number.abs(), significant),
        None => Decimal::shortest(number.abs()),
    };
    let mut text = Text::new(buffer);
    if number < 0.0 {
        text.push(b'-');
    }
    push_scientific(&mut text, decimal.digits(), decimal.exponent);
    text.finish()
}

/// The length of the `StrUnsignedDecimalLiteral` of ECMAScript that `text` starts with, `Infinity`
/// apart: what `parseFloat` reads behind the sign. 0: none.
pub fn decimal_literal_len(text: &[u8]) -> usize {
    let digits = |from: usize| {
        text.get(from..)
            .unwrap_or_default()
            .iter()
            .take_while(|c| c.is_ascii_digit())
            .count()
    };
    let whole = digits(0);
    let mut len = whole;
    let mut fraction = 0;
    if text.get(len) == Some(&b'.') {
        fraction = digits(len + 1);
        if whole + fraction > 0 {
            len += 1 + fraction;
        }
    }
    if whole + fraction == 0 {
        return 0;
    }
    if matches!(text.get(len), Some(b'e' | b'E')) {
        let sign = usize::from(matches!(text.get(len + 1), Some(b'+' | b'-')));
        let exponent = digits(len + 1 + sign);
        if exponent > 0 {
            len += 1 + sign + exponent;
        }
    }
    len
}

/// The decimal number that `text` starts with, and how many bytes it is: an optional sign, then
/// what [`decimal_literal_len`] accepts. No space before it, no `Infinity`, no `NaN`, no other
/// radix. `None` if `text` starts with no number.
pub fn parse_prefix(text: &[u8]) -> Option<(f64, usize)> {
    let sign = usize::from(matches!(text.first(), Some(b'+' | b'-')));
    let unsigned = decimal_literal_len(&text[sign..]);
    if unsigned == 0 {
        return None;
    }
    let len = sign + unsigned;
    let number = core::str::from_utf8(&text[..len]).ok()?.parse().ok()?;
    Some((number, len))
}

#[cfg(test)]
mod tests;

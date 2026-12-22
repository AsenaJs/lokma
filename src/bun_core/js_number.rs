//! `parseFloat` and `parseInt` of ECMAScript, for `bun test` and `bun lint`.

/// The value of ASCII text that `js_decimal_literal_len` accepts.
fn decimal_value(text: &[u8]) -> f64 {
    std::str::from_utf8(text)
        .ok()
        .and_then(|text| text.parse().ok())
        .unwrap_or(f64::NAN)
}

/// The value of `digits` in `radix`. `None` if it isn't a number, or if it has more digits than this can round
/// correctly.
fn integer_value(digits: &[u8], radix: u32) -> Option<f64> {
    if radix == 10 {
        return Some(decimal_value(digits));
    }
    if radix.is_power_of_two() {
        return crate::fmt::parse_digits_of_bits(digits, radix.trailing_zeros());
    }
    let mut value: u128 = 0;
    for &digit in digits {
        let digit = char::from(digit).to_digit(radix)?;
        value = value
            .checked_mul(u128::from(radix))?
            .checked_add(u128::from(digit))?;
    }
    Some(value as f64)
}

fn split_sign(text: &[u8]) -> (f64, &[u8]) {
    match text {
        [b'-', rest @ ..] => (-1.0, rest),
        [b'+', rest @ ..] => (1.0, rest),
        _ => (1.0, text),
    }
}

/// `parseFloat(text)`
pub fn parse_float(text: &[u8]) -> f64 {
    let (sign, unsigned) = split_sign(crate::strings::trim_js_whitespace_start(text));
    if unsigned.starts_with(b"Infinity") {
        return sign * f64::INFINITY;
    }
    match crate::fmt::js_decimal_literal_len(unsigned) {
        0 => f64::NAN,
        len => sign * decimal_value(&unsigned[..len]),
    }
}

/// `parseInt(text, radix)`, where `radix` has already gone through `ToInt32`. `None` if this can't compute the result.
pub fn parse_int(text: &[u8], radix: i32) -> Option<f64> {
    let (sign, mut digits) = split_sign(crate::strings::trim_js_whitespace_start(text));
    let mut radix = radix;
    if radix != 0 && !(2..=36).contains(&radix) {
        return Some(f64::NAN);
    }
    if matches!(radix, 0 | 16)
        && let [b'0', b'x' | b'X', rest @ ..] = digits
    {
        digits = rest;
        radix = 16;
    }
    let radix = if radix == 0 { 10 } else { radix as u32 };
    let len = digits
        .iter()
        .take_while(|&&c| char::from(c).is_digit(radix))
        .count();
    if len == 0 {
        return Some(f64::NAN);
    }
    Some(sign * integer_value(&digits[..len], radix)?)
}

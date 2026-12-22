use core::cmp::Ordering;

/// The npm package `natural-compare`, which snapshots, and the lint rules `sort-keys` and `member-ordering`, sort with. It's like
/// [`super::order_utf16`], but a run of digits compares as a number, and ASCII is ordered punctuation, digits, upper
/// case, lower case.
pub fn natural_compare(a: &[u8], b: &[u8]) -> Ordering {
    /// The code unit `code`'s position in the order.
    fn rank(code: u32) -> u32 {
        match code {
            code @ (..45 | 128..) => code,
            45 => 65,
            code @ ..48 => code - 1,
            code @ ..58 => code + 18,
            code @ ..65 => code - 11,
            code @ ..91 => code + 11,
            code @ ..97 => code - 37,
            code @ ..123 => code + 5,
            code => code - 63,
        }
    }
    fn code_at<T: Copy + Into<u32>>(text: &[T], at: usize) -> u32 {
        rank(text.get(at).map_or(0, |&c| c.into()))
    }
    /// The number that starts at `start`, and where it ends.
    fn number_at<T: Copy + Into<u32>>(text: &[T], start: usize) -> (f64, usize) {
        let mut end = start;
        while let 66..76 = code_at(text, end) {
            end += 1;
        }
        let digits = text[start..end].iter().map(|&c| {
            let code: u32 = c.into();
            code as u8
        });
        let value = match end - start {
            ..=15 => digits.fold(0u64, |value, digit| value * 10 + u64::from(digit - b'0')) as f64,
            _ => crate::fmt::parse_f64(&digits.collect::<Vec<u8>>()).unwrap_or(f64::INFINITY),
        };
        (value, end)
    }
    fn compare_units<T: Copy + Into<u32>>(a: &[T], b: &[T]) -> Ordering {
        let (mut at_a, mut at_b) = (0, 0);
        loop {
            let (code_a, code_b) = (code_at(a, at_a), code_at(b, at_b));
            let is_number = |code| (67..76).contains(&code);
            if is_number(code_a) && is_number(code_b) {
                let ((value_a, end_a), (value_b, end_b)) = (number_at(a, at_a), number_at(b, at_b));
                if value_a != value_b {
                    return value_a.total_cmp(&value_b);
                }
                (at_a, at_b) = (end_a, end_b);
                continue;
            }
            if code_a != code_b {
                return code_a.cmp(&code_b);
            }
            if code_b == 0 {
                return Ordering::Equal;
            }
            at_a += 1;
            at_b += 1;
        }
    }
    if a == b {
        return Ordering::Equal;
    }
    if super::first_non_ascii(a).is_none() && super::first_non_ascii(b).is_none() {
        return compare_units(a, b);
    }
    compare_units(&super::wtf8_to_utf16(a), &super::wtf8_to_utf16(b))
}

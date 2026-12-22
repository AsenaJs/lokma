//! The two kinds of code units a JavaScript string holds.

use bun_highway::text as kernels;

const SCALAR_HEAD: usize = 16;

mod sealed {
    pub trait Sealed {}
    impl Sealed for u8 {}
    impl Sealed for u16 {}
}

/// A Latin-1 byte or a UTF-16 code unit.
pub trait Unit: Copy + Eq + sealed::Sealed + 'static {
    /// The unit as a number.
    fn value(self) -> u32;
    /// The unit of the low bits of `value`.
    fn from_value(value: u32) -> Self;
    #[doc(hidden)]
    fn index_of_escape(units: &[Self]) -> usize;
    #[doc(hidden)]
    fn index_of_html_escape(units: &[Self]) -> usize;
    #[doc(hidden)]
    fn html_escape_extra_len(units: &[Self]) -> usize;
    #[doc(hidden)]
    fn width_excluding_ansi(units: &[Self], ambiguous_as_wide: bool) -> usize;
}

impl Unit for u8 {
    #[inline]
    fn value(self) -> u32 {
        u32::from(self)
    }

    #[inline]
    fn from_value(value: u32) -> Self {
        value as u8
    }

    #[inline]
    fn index_of_escape(units: &[u8]) -> usize {
        kernels::index_of_escape8(units)
    }

    #[inline]
    fn index_of_html_escape(units: &[u8]) -> usize {
        kernels::index_of_html_escape8(units)
    }

    #[inline]
    fn html_escape_extra_len(units: &[u8]) -> usize {
        kernels::html_escape_extra_len8(units)
    }

    #[inline]
    fn width_excluding_ansi(units: &[u8], ambiguous_as_wide: bool) -> usize {
        crate::width::latin1_width(units, false, ambiguous_as_wide)
    }
}

impl Unit for u16 {
    #[inline]
    fn value(self) -> u32 {
        u32::from(self)
    }

    #[inline]
    fn from_value(value: u32) -> Self {
        value as u16
    }

    #[inline]
    fn index_of_escape(units: &[u16]) -> usize {
        kernels::index_of_escape16(units)
    }

    #[inline]
    fn index_of_html_escape(units: &[u16]) -> usize {
        kernels::index_of_html_escape16(units)
    }

    #[inline]
    fn html_escape_extra_len(units: &[u16]) -> usize {
        kernels::html_escape_extra_len16(units)
    }

    #[inline]
    fn width_excluding_ansi(units: &[u16], ambiguous_as_wide: bool) -> usize {
        crate::width::utf16_width(units, false, ambiguous_as_wide)
    }
}

/// Index of the first ESC or C1 control of an escape sequence, C1 ST included.
///
/// The escape is usually near, so the first units are read here and the kernel takes the rest.
#[inline]
pub(crate) fn find_escape<T: Unit>(units: &[T]) -> Option<usize> {
    let head = units.len().min(SCALAR_HEAD);
    for (index, unit) in units[..head].iter().enumerate() {
        if crate::ansi::is_escape_or_st(unit.value()) {
            return Some(index);
        }
    }
    if head == units.len() {
        return None;
    }
    let index = head + T::index_of_escape(&units[head..]);
    (index < units.len()).then_some(index)
}

/// The code point at `index` and the units it takes. A surrogate without its pair is itself.
#[inline]
pub(crate) fn code_point_at<T: Unit>(units: &[T], index: usize) -> (u32, usize) {
    let first = units[index].value();
    if (0xD800..0xDC00).contains(&first)
        && let Some(second) = units.get(index + 1)
        && (0xDC00..0xE000).contains(&second.value())
    {
        return (
            0x10000 + ((first - 0xD800) << 10) + (second.value() - 0xDC00),
            2,
        );
    }
    (first, 1)
}

/// Index of the first item that is wanted, or the length.
///
/// Whole blocks are tested without a branch inside, which the compiler turns into vector code.
#[inline]
pub(crate) fn find_in_blocks<T>(items: &[T], is_wanted: impl Fn(&T) -> bool) -> usize {
    const BLOCK: usize = 32;
    let mut at = 0;
    for block in items.as_chunks::<BLOCK>().0 {
        if block
            .iter()
            .fold(false, |found, item| found | is_wanted(item))
        {
            break;
        }
        at += BLOCK;
    }
    at + items[at..]
        .iter()
        .position(is_wanted)
        .unwrap_or(items.len() - at)
}

/// Index of the first unit outside `0x20..=0x7E`, or the length.
#[inline]
pub(crate) fn first_non_printable_ascii<T: Unit>(units: &[T]) -> usize {
    find_in_blocks(units, |unit| unit.value().wrapping_sub(0x20) > 0x5E)
}

/// Appends `ascii` to `out` as units.
pub(crate) fn append_ascii<T: Unit>(
    out: &mut Vec<T>,
    ascii: &[u8],
) -> Result<(), crate::OutOfMemory> {
    crate::reserve(out, ascii.len())?;
    out.extend(ascii.iter().map(|&byte| T::from_value(u32::from(byte))));
    Ok(())
}

/// Appends the decimal digits of `number` to `out`.
pub(crate) fn append_decimal<T: Unit>(
    out: &mut Vec<T>,
    number: u32,
) -> Result<(), crate::OutOfMemory> {
    let mut digits = [0; 10];
    let mut start = digits.len();
    let mut rest = number;
    loop {
        start -= 1;
        digits[start] = b'0' + (rest % 10) as u8;
        rest /= 10;
        if rest == 0 {
            break;
        }
    }
    append_ascii(out, &digits[start..])
}

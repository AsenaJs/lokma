//! Kernels of the text APIs: terminal width, ANSI escape sequences and HTML escaping.
//!
//! The symbols are in `src/jsc/bindings/highway_strings.cpp`. A test that links without the C++
//! objects defines them itself.

unsafe extern "C" {
    fn highway_visible_latin1_width(input: *const u8, len: usize) -> usize;
    fn highway_visible_latin1_width_exclude_ansi(input: *const u8, len: usize) -> usize;
    fn highway_visible_utf16_width(input: *const u16, len: usize, width: *mut usize) -> usize;
    fn highway_count_printable_ascii16(input: *const u16, len: usize) -> usize;
    fn highway_first_non_ascii16(input: *const u16, len: usize) -> usize;
    fn highway_first_non_ascii8(input: *const u8, len: usize) -> usize;
    fn highway_index_of_escape_char8(input: *const u8, len: usize) -> usize;
    fn highway_index_of_escape_char16(input: *const u16, len: usize) -> usize;
    fn highway_index_of_html_escape_char8(text: *const u8, len: usize) -> usize;
    fn highway_index_of_html_escape_char16(text: *const u16, len: usize) -> usize;
    fn highway_html_escape_extra_len8(text: *const u8, len: usize) -> usize;
    fn highway_html_escape_extra_len16(text: *const u16, len: usize) -> usize;
}

macro_rules! kernel {
    ($(#[$doc:meta])* $name:ident($unit:ty) = $symbol:ident) => {
        $(#[$doc])*
        ///
        /// The kernel reads the `len` units of the slice and nothing else.
        #[inline]
        pub fn $name(input: &[$unit]) -> usize {
            if input.is_empty() {
                return 0;
            }
            unsafe { $symbol(input.as_ptr(), input.len()) }
        }
    };
}

kernel! {
    /// Terminal width of Latin-1 text, escape bytes counted as the controls they are.
    visible_latin1_width(u8) = highway_visible_latin1_width
}
kernel! {
    /// Terminal width of Latin-1 text without its ANSI escape sequences.
    visible_latin1_width_exclude_ansi(u8) = highway_visible_latin1_width_exclude_ansi
}
kernel! {
    /// How many units are in `0x20..=0x7E`.
    count_printable_ascii16(u16) = highway_count_printable_ascii16
}
kernel! {
    /// Index of the first unit above `0x7F`, or the length.
    first_non_ascii16(u16) = highway_first_non_ascii16
}
kernel! {
    /// Index of the first byte above `0x7F`, or the length.
    first_non_ascii8(u8) = highway_first_non_ascii8
}
kernel! {
    /// Index of the first ESC or C1 control of an escape sequence (C1 ST included), or the length.
    index_of_escape8(u8) = highway_index_of_escape_char8
}
kernel! {
    /// As [`index_of_escape8`], for UTF-16.
    index_of_escape16(u16) = highway_index_of_escape_char16
}
kernel! {
    /// Index of the first of `& < > " '`, or the length.
    index_of_html_escape8(u8) = highway_index_of_html_escape_char8
}
kernel! {
    /// As [`index_of_html_escape8`], for UTF-16.
    index_of_html_escape16(u16) = highway_index_of_html_escape_char16
}
kernel! {
    /// How many units longer the text is after HTML escaping.
    html_escape_extra_len8(u8) = highway_html_escape_extra_len8
}
kernel! {
    /// As [`html_escape_extra_len8`], for UTF-16.
    html_escape_extra_len16(u16) = highway_html_escape_extra_len16
}

/// Counts the leading units that are each a grapheme cluster of a fixed width, up to the first one
/// that needs the grapheme rules. Returns how many those are, and their width.
///
/// The kernel reads the `len` units of the slice and writes `width`.
#[inline]
pub fn visible_utf16_width(input: &[u16]) -> (usize, usize) {
    if input.is_empty() {
        return (0, 0);
    }
    let mut width = 0;
    let consumed = unsafe { highway_visible_utf16_width(input.as_ptr(), input.len(), &mut width) };
    (consumed, width)
}

//! SGR (Select Graphic Rendition) codes: which one closes which.

/// The code that ends the style that `open` starts, or 0 if there is none: then only a full reset
/// does.
pub(crate) fn close_code(open: u32) -> u32 {
    match open {
        1 | 2 => 22,
        3 | 20 => 23,
        4 | 21 => 24,
        5 | 6 => 25,
        7 => 27,
        8 => 28,
        9 => 29,
        30..=38 | 90..=97 => 39,
        40..=48 | 100..=107 => 49,
        51 | 52 => 54,
        53 => 55,
        58 => 59,
        73 | 74 => 75,
        _ => 0,
    }
}

/// Whether the code ends a style and starts none.
pub(crate) fn is_end_code(code: u32) -> bool {
    matches!(
        code,
        0 | 22..=25 | 27..=29 | 39 | 49 | 54 | 55 | 59 | 75
    )
}

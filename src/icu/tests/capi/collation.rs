//! The order of texts against that of the stock `bun`: the expected values are what its `localeCompare` returns.

unsafe extern "C" {
    fn Bun__collateUTF8(
        is_numeric_and_base: bool,
        a: *const u8,
        a_length: usize,
        b: *const u8,
        b_length: usize,
    ) -> i32;
    fn Bun__collatorCompareUTF16(
        settings: u32,
        a: *const u16,
        a_length: usize,
        b: *const u16,
        b_length: usize,
    ) -> i32;
}

fn compare_utf16(settings: u32, a: &[u16], b: &[u16]) -> i32 {
    unsafe { Bun__collatorCompareUTF16(settings, a.as_ptr(), a.len(), b.as_ptr(), b.len()) }
}

fn compare_utf8(is_numeric_and_base: bool, a: &str, b: &str) -> i32 {
    unsafe {
        Bun__collateUTF8(
            is_numeric_and_base,
            a.as_ptr(),
            a.len(),
            b.as_ptr(),
            b.len(),
        )
    }
}

/// UTF-16 texts in the order of `localeCompare`. Those of a group compare as equal.
const ORDER: &[&[&[u16]]] = &[
    &[&[], &[0xad], &[0x200b], &[0x0]],
    &[&[0x301]],
    &[&[0x9]],
    &[&[0x20]],
    &[&[0x5f]],
    &[&[0x2d]],
    &[&[0x2c]],
    &[&[0x3b]],
    &[&[0x3a]],
    &[&[0x21]],
    &[&[0x3f]],
    &[&[0x2e]],
    &[&[0x27]],
    &[&[0x22]],
    &[&[0x28]],
    &[&[0x29]],
    &[&[0x5b]],
    &[&[0x5d]],
    &[&[0x7b]],
    &[&[0x7d]],
    &[&[0x40]],
    &[&[0x2a]],
    &[&[0x2f]],
    &[&[0x5c]],
    &[&[0x26]],
    &[&[0x23]],
    &[&[0x25]],
    &[&[0x60]],
    &[&[0x5e]],
    &[&[0x2b]],
    &[&[0x3c]],
    &[&[0x3d]],
    &[&[0x3e]],
    &[&[0x7c]],
    &[&[0x7e]],
    &[&[0xd83c, 0xddf9, 0xd83c, 0xddf7]],
    &[&[0x2764], &[0x2764, 0xfe0f]],
    &[&[0xd83d, 0xdc4d]],
    &[&[0xd83d, 0xdc4d, 0xd83c, 0xdffd]],
    &[&[0xd83d, 0xde00]],
    &[&[0xd83d, 0xde01]],
    &[&[0x24]],
    &[&[0x30]],
    &[&[0x31]],
    &[&[0xff11]],
    &[&[0x2460]],
    &[&[0x31, 0x2e, 0x35]],
    &[&[0xbc]],
    &[&[0x31, 0x30]],
    &[&[0x32]],
    &[&[0x39]],
    &[&[0x61]],
    &[&[0x41]],
    &[&[0xe1], &[0x61, 0x301]],
    &[&[0xc1]],
    &[&[0xe0]],
    &[&[0xe2]],
    &[&[0xe5]],
    &[&[0xc5], &[0x41, 0x30a], &[0x212b]],
    &[&[0xe4]],
    &[&[0xc4]],
    &[&[0xe3]],
    &[&[0x61, 0x301, 0x327], &[0x61, 0x327, 0x301]],
    &[&[0x105]],
    &[&[0x61, 0x20, 0x62]],
    &[&[0x61, 0x2d, 0x62]],
    &[&[0x61, 0x27, 0x62]],
    &[&[0x61, 0x31]],
    &[&[0x61, 0x31, 0x30]],
    &[&[0x61, 0x32]],
    &[&[0x61, 0x61]],
    &[&[0x61, 0x62], &[0x61, 0xad, 0x62], &[0x61, 0x0, 0x62]],
    &[&[0x61, 0x42]],
    &[&[0x41, 0x62]],
    &[&[0x41, 0x42]],
    &[&[0x61, 0x62, 0x63]],
    &[&[0x61, 0x65]],
    &[&[0xe6]],
    &[&[0x61, 0x66]],
    &[&[0x61, 0xdc00]],
    &[&[0x62]],
    &[&[0x42]],
    &[&[0x63]],
    &[&[0xe7], &[0xe7], &[0x63, 0x327]],
    &[&[0x63, 0x6f, 0x74, 0x65]],
    &[&[0x63, 0x6f, 0x74, 0xe9]],
    &[&[0x63, 0xf4, 0x74, 0x65]],
    &[&[0x63, 0xf4, 0x74, 0xe9]],
    &[&[0x64, 0x17e]],
    &[&[0x1c6]],
    &[&[0x1c5]],
    &[&[0x1c4]],
    &[&[0xe9], &[0x65, 0x301]],
    &[&[0xe8]],
    &[&[0xea]],
    &[&[0xeb]],
    &[&[0x66, 0x69]],
    &[&[0xfb01]],
    &[&[0x67]],
    &[&[0x11f]],
    &[&[0x68]],
    &[&[0x69]],
    &[&[0x49]],
    &[&[0x130], &[0x49, 0x307]],
    &[&[0x2163]],
    &[&[0x131]],
    &[&[0x6a]],
    &[&[0x6f]],
    &[&[0xf6]],
    &[&[0xf8]],
    &[&[0x6f, 0x65]],
    &[&[0x153]],
    &[&[0x71, 0x307, 0x323], &[0x71, 0x323, 0x307]],
    &[&[0x73]],
    &[&[0x15f]],
    &[&[0x73, 0x73]],
    &[&[0xdf]],
    &[&[0x73, 0x74]],
    &[&[0x74]],
    &[&[0x75]],
    &[&[0xfc]],
    &[&[0x7a]],
    &[&[0x5a]],
    &[&[0x7a, 0x65, 0x62, 0x72, 0x61]],
    &[&[0x3b1]],
    &[&[0x391]],
    &[&[0x3ac]],
    &[&[0x3b2]],
    &[&[0x3b3]],
    &[&[0x3c9]],
    &[&[0x3a9]],
    &[&[0x430]],
    &[&[0x410]],
    &[&[0x431]],
    &[&[0x432]],
    &[&[0x435]],
    &[&[0x451]],
    &[&[0x436]],
    &[&[0x456]],
    &[&[0x457]],
    &[&[0x44f]],
    &[&[0x42f]],
    &[&[0x5d0]],
    &[&[0x627]],
    &[&[0x628]],
    &[&[0xe01]],
    &[&[0xe40, 0xe01]],
    &[&[0x3131]],
    &[&[0xac00]],
    &[&[0xd55c]],
    &[&[0x3041]],
    &[&[0x3042]],
    &[&[0x30a2]],
    &[&[0xff71]],
    &[&[0x304b]],
    &[&[0x304c]],
    &[&[0x4e00]],
    &[&[0x4e01]],
    &[&[0x4e2d]],
    &[&[0x9fa5]],
    &[&[0xd800]],
    &[&[0xfffd]],
    &[&[0xffff]],
];

const PAIRS: [(&str, &str); 10] = [
    ("a", "A"),
    ("a", "á"),
    ("a", "b"),
    ("a2", "a10"),
    ("a-b", "ab"),
    ("côte", "coté"),
    ("A", "a"),
    ("ä", "z"),
    ("1", "①"),
    ("ß", "ss"),
];

/// The settings of `collation.c`, and what the options or the locale that give them return for each of `PAIRS`.
const SETTINGS: &[(u32, [i32; 10])] = &[
    (0, [-1, -1, -1, 1, -1, 1, 1, -1, -1, 1]),
    (1, [0, 0, -1, 1, -1, 0, 0, -1, 0, 0]),
    (2, [0, -1, -1, 1, -1, 1, 0, -1, 0, 1]),
    (5, [-1, 0, -1, 1, -1, 0, 1, -1, 0, 0]),
    (8, [-1, -1, -1, -1, -1, 1, 1, -1, -1, 1]),
    (9, [0, 0, -1, -1, -1, 0, 0, -1, -1, 0]),
    (16, [1, -1, -1, 1, -1, 1, -1, -1, -1, 1]),
    (32, [-1, -1, -1, 1, -1, 1, 1, -1, -1, 1]),
    (64, [-1, -1, -1, 1, 0, 1, 1, -1, -1, 1]),
    (128, [-1, -1, -1, 1, -1, -1, 1, -1, -1, 1]),
    (256, [-1, -1, -1, 1, -1, 1, 1, -1, -1, 1]),
    (257, [0, 0, -1, 1, -1, 0, 0, -1, 0, 0]),
];

#[test]
fn texts_in_the_order_of_bun() {
    for (i, group) in ORDER.iter().enumerate() {
        for (j, other) in ORDER.iter().enumerate() {
            let expected = i.cmp(&j) as i32;
            for a in *group {
                for b in *other {
                    assert_eq!(compare_utf16(0, a, b), expected, "{a:x?} {b:x?}");
                    if let (Ok(a), Ok(b)) = (String::from_utf16(a), String::from_utf16(b)) {
                        assert_eq!(compare_utf8(false, &a, &b), expected, "{a:?} {b:?}");
                    }
                }
            }
        }
    }
}

#[test]
fn each_setting() {
    for &(settings, expected) in SETTINGS {
        let found = PAIRS.map(|(a, b)| {
            let utf16 = |text: &str| text.encode_utf16().collect::<Vec<u16>>();
            compare_utf16(settings, &utf16(a), &utf16(b))
        });
        assert_eq!(found, expected, "settings {settings:#x}");
    }
}

#[test]
fn numeric_and_base() {
    for (a, b) in PAIRS {
        let utf16 = |text: &str| text.encode_utf16().collect::<Vec<u16>>();
        assert_eq!(
            compare_utf8(true, a, b),
            compare_utf16(9, &utf16(a), &utf16(b))
        );
    }
}

#[test]
fn many_threads_compare_at_once() {
    std::thread::scope(|scope| {
        for settings in 0..8 {
            scope.spawn(move || {
                for _ in 0..100 {
                    assert_eq!(compare_utf16(settings, &[0x61], &[0x62]), -1);
                }
            });
        }
    });
}

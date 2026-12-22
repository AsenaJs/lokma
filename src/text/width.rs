//! Terminal column width, aware of ANSI escape sequences, grapheme clusters (ZWJ emoji, regional
//! indicator flags, keycaps, variation selectors) and East Asian Width.
//!
//! In Latin-1 and UTF-16 the runs of ASCII are counted by the kernels of `bun_highway`.

use bun_highway::text as kernels;

use crate::ansi::{consume_ansi, is_escape};
use crate::grapheme::Segmenter;
use crate::tables::{STAGE1, STAGE2, STAGE3};
use crate::unit::{Unit, code_point_at, find_escape, find_in_blocks};

const WIDTH_SHIFT: u16 = 5;
const AMBIGUOUS_WIDTH: u16 = 3;
const EMOJI: u16 = 0x80;
const ALONE_SHIFT: u16 = 8;
const ALONE_AMBIGUOUS: u16 = 0x400;
/// Below this, a loop is faster than a call of a kernel.
const SHORT: usize = 16;

/// The table value of a code point. What is above the last code point is like it.
#[inline]
pub(crate) fn fused(code_point: u32) -> u16 {
    let code_point = code_point.min(0x10FFFF) as usize;
    let stage2 = usize::from(STAGE1[code_point >> 8]) + (code_point & 0xFF);
    STAGE3[usize::from(STAGE2[stage2])]
}

#[inline]
fn width_of_packed(packed: u16, ambiguous_as_wide: bool) -> u8 {
    match (packed >> WIDTH_SHIFT) & 3 {
        AMBIGUOUS_WIDTH => 1 + u8::from(ambiguous_as_wide),
        width => width as u8,
    }
}

/// The width of one code point, without the rules of clusters.
#[inline]
pub(crate) fn code_point_width(code_point: u32, ambiguous_as_wide: bool) -> u8 {
    width_of_packed(fused(code_point), ambiguous_as_wide)
}

/// The code points of one grapheme cluster, from which its width follows: flags, keycaps, emoji
/// with a skin tone or a ZWJ and variation selectors override the sum of the widths.
#[derive(Clone, Copy, Default)]
pub(crate) struct Cluster {
    first: u32,
    sum: u16,
    base: u8,
    count: u8,
    is_emoji: bool,
    is_keycap: bool,
    is_regional_indicator: bool,
    has_skin_tone: bool,
    has_zwj: bool,
    has_vs15: bool,
    has_vs16: bool,
}

fn is_regional_indicator(code_point: u32) -> bool {
    (0x1F1E6..=0x1F1FF).contains(&code_point)
}

fn is_skin_tone(code_point: u32) -> bool {
    (0x1F3FB..=0x1F3FF).contains(&code_point)
}

impl Cluster {
    #[inline]
    pub(crate) fn new(code_point: u32, packed: u16, ambiguous_as_wide: bool) -> Self {
        if code_point < 0x80 {
            let width = u8::from((0x20..0x7F).contains(&code_point));
            return Cluster {
                first: code_point,
                sum: u16::from(width),
                base: width,
                count: 1,
                ..Cluster::default()
            };
        }
        let width = width_of_packed(packed, ambiguous_as_wide);
        Cluster {
            first: code_point,
            sum: u16::from(width),
            base: width,
            count: 1,
            is_emoji: packed & EMOJI != 0,
            is_keycap: code_point == 0x20E3,
            is_regional_indicator: is_regional_indicator(code_point),
            has_skin_tone: is_skin_tone(code_point),
            has_zwj: code_point == 0x200D,
            has_vs15: false,
            has_vs16: false,
        }
    }

    #[inline]
    pub(crate) fn add(&mut self, code_point: u32, packed: u16, ambiguous_as_wide: bool) {
        self.count = self.count.saturating_add(1);
        self.is_keycap |= code_point == 0x20E3;
        self.is_regional_indicator |= is_regional_indicator(code_point);
        self.has_skin_tone |= is_skin_tone(code_point);
        self.has_zwj |= code_point == 0x200D;
        self.has_vs15 |= code_point == 0xFE0E;
        self.has_vs16 |= code_point == 0xFE0F;
        self.sum = (self.sum + u16::from(width_of_packed(packed, ambiguous_as_wide))).min(1023);
    }

    pub(crate) fn width(&self) -> usize {
        if self.count == 0 {
            return 0;
        }
        if (self.is_regional_indicator && self.count >= 2) || self.is_keycap {
            return 2;
        }
        if self.is_regional_indicator {
            return 1;
        }
        if self.is_emoji && (self.has_skin_tone || self.has_zwj) {
            return 2;
        }
        if self.has_vs15 || self.has_vs16 {
            let is_widened =
                self.has_vs16 && (self.is_emoji || self.first == 0xA9 || self.first == 0xAE);
            if self.base == 2 || is_widened {
                return 2;
            }
            return usize::from(self.base);
        }
        usize::from(self.sum)
    }
}

#[inline]
fn latin1_scalar_width(byte: u8) -> usize {
    usize::from(!((0x7F..=0x9F).contains(&byte) || byte < 0x20 || byte == 0xAD))
}

#[inline]
fn latin1_run_width(input: &[u8]) -> usize {
    if input.len() < SHORT {
        return input.iter().map(|&byte| latin1_scalar_width(byte)).sum();
    }
    kernels::visible_latin1_width(input)
}

/// The width of Latin-1 text. With `count_ansi` the bytes of escape sequences count as any other.
pub fn latin1_width(input: &[u8], count_ansi: bool, ambiguous_as_wide: bool) -> usize {
    match (count_ansi, ambiguous_as_wide) {
        (true, false) => latin1_run_width(input),
        (false, false) => kernels::visible_latin1_width_exclude_ansi(input),
        (true, true) => input
            .iter()
            .map(|&byte| usize::from(code_point_width(u32::from(byte), true)))
            .sum(),
        (false, true) => {
            let mut at = 0;
            let mut width = 0;
            while at < input.len() {
                if is_escape(u32::from(input[at])) {
                    at = consume_ansi::<false, u8>(input, at);
                    continue;
                }
                width += usize::from(code_point_width(u32::from(input[at]), true));
                at += 1;
            }
            width
        }
    }
}

struct Utf16Width<'a> {
    input: &'a [u16],
    total: usize,
    cluster: Cluster,
    segmenter: Segmenter,
    /// The table value of the last code point, escape sequences not counted.
    previous: Option<u16>,
    ambiguous_as_wide: bool,
    /// Where the next escape unit is, or the end, from the last search for it. It holds until the text
    /// before it is consumed, so that many short runs of ASCII cost one search.
    next_esc: usize,
}

impl Utf16Width<'_> {
    fn add(&mut self, code_point: u32) {
        let packed = fused(code_point);
        match self.previous {
            Some(previous) if !self.segmenter.breaks_packed(previous, packed) => {
                self.cluster.add(code_point, packed, self.ambiguous_as_wide);
            }
            previous => {
                if previous.is_some() {
                    self.total += self.cluster.width();
                }
                self.cluster = Cluster::new(code_point, packed, self.ambiguous_as_wide);
            }
        }
        self.previous = Some(packed);
    }

    /// The last unit of a run that was counted as a whole starts a cluster, so that a mark, a jamo
    /// or a ZWJ after the run joins it. Its width is not in the count of the run.
    fn seed(&mut self, code_point: u32, packed: u16) {
        self.total += self.cluster.width();
        self.cluster = Cluster::new(code_point, packed, self.ambiguous_as_wide);
        self.previous = Some(packed);
        self.segmenter = Segmenter::default();
    }

    /// Consumes text from `from` to the end, or to the next escape introducer if
    /// `stop_at_escape`. Returns where it stopped. The calls with `stop_at_escape` must go forward.
    fn add_run(&mut self, from: usize, stop_at_escape: bool) -> usize {
        let input = self.input;
        let mut at = from;
        loop {
            let rest = &input[at..];
            let first = rest.first().map(|&unit| u32::from(unit));
            if !self.ambiguous_as_wide
                && first.is_some_and(|unit| unit >= 0x20 && !(0xD800..0xE000).contains(&unit))
            {
                let (consumed, width) = kernels::visible_utf16_width(rest);
                if consumed > 0 {
                    let last = u32::from(rest[consumed - 1]);
                    let packed = fused(last);
                    self.seed(last, packed);
                    self.total += width - usize::from(width_of_packed(packed, false));
                    at += consumed;
                    continue;
                }
            }

            let Some(first) = first else { break };
            if stop_at_escape && is_escape(first) {
                break;
            }

            let mut ascii = 0;
            if first <= 0x7F {
                let mut bound = rest.len();
                if stop_at_escape {
                    if self.next_esc <= at {
                        self.next_esc = find_escape(rest).map_or(input.len(), |offset| at + offset);
                    }
                    bound = self.next_esc - at;
                }
                ascii = kernels::first_non_ascii16(&rest[..bound]);
            }
            if ascii > 0 {
                let last = u32::from(rest[ascii - 1]);
                self.seed(last, fused(last));
                if ascii > 1 {
                    self.total += count_printable_ascii(&rest[..ascii - 1]);
                }
                at += ascii;
                continue;
            }

            let (code_point, length) = code_point_at(input, at);
            at += length;
            if !(0xD800..0xE000).contains(&code_point) {
                self.add(code_point);
            }
        }
        at
    }
}

#[inline]
fn count_printable_ascii(input: &[u16]) -> usize {
    if input.len() < SHORT {
        return input
            .iter()
            .filter(|&&unit| (0x20..0x7F).contains(&unit))
            .count();
    }
    kernels::count_printable_ascii16(input)
}

/// The width of UTF-16 text. With `count_ansi` the units of escape sequences count as any other.
/// A surrogate without its pair has no width and does not end a cluster.
pub fn utf16_width(input: &[u16], count_ansi: bool, ambiguous_as_wide: bool) -> usize {
    let mut accumulator = Utf16Width {
        input,
        total: 0,
        cluster: Cluster::default(),
        segmenter: Segmenter::default(),
        previous: None,
        ambiguous_as_wide,
        next_esc: 0,
    };
    if count_ansi {
        accumulator.add_run(0, false);
    } else {
        let mut at = 0;
        while at < input.len() {
            if is_escape(u32::from(input[at])) {
                at = consume_ansi::<false, u16>(input, at);
                continue;
            }
            at = accumulator.add_run(at, true);
        }
    }
    accumulator.total + accumulator.cluster.width()
}

fn utf8_sequence_length(first: u8) -> usize {
    match first {
        0xC0..=0xDF => 2,
        0xE0..=0xEF => 3,
        0xF0..=0xF7 => 4,
        _ => 1,
    }
}

/// The code point of the WTF-8 sequence that `bytes` starts with, or U+FFFD if it is not one, and
/// the bytes it claims.
fn decode_wtf8(bytes: &[u8]) -> (u32, usize) {
    const REPLACEMENT: u32 = 0xFFFD;
    let length = utf8_sequence_length(bytes[0]);
    if length == 1 {
        return (REPLACEMENT, 1);
    }
    let mut code_point = u32::from(bytes[0]) & (0x7F >> length);
    for index in 1..length {
        let byte = bytes.get(index).copied().unwrap_or(0);
        if byte & 0xC0 != 0x80 {
            return (REPLACEMENT, length);
        }
        code_point = (code_point << 6) | u32::from(byte & 0x3F);
    }
    let lowest = [0x80, 0x800, 0x10000][length - 2];
    if code_point < lowest || code_point > 0x10FFFF {
        return (REPLACEMENT, length);
    }
    (code_point, length)
}

/// The width of UTF-8 without escape sequences: each code point alone, without the rules of
/// clusters.
///
/// The runs of ASCII are counted by loops that the compiler vectorizes, so that what links only the
/// parser needs no kernel for them.
fn utf8_run_width(mut bytes: &[u8]) -> usize {
    let mut width = 0;
    loop {
        let ascii = if bytes.first().is_some_and(|&byte| byte > 0x7F) {
            0
        } else {
            find_in_blocks(bytes, |byte| !byte.is_ascii())
        };
        width += bytes[..ascii]
            .iter()
            .map(|&byte| usize::from(byte.wrapping_sub(0x20) <= 0x5E))
            .sum::<usize>();
        if ascii == bytes.len() {
            return width;
        }
        let (code_point, length) = decode_wtf8(&bytes[ascii..]);
        width += usize::from(code_point_width(code_point, false));
        bytes = &bytes[(ascii + length).min(bytes.len())..];
    }
}

/// Where the next escape sequence of UTF-8 text starts.
fn find_utf8_escape(bytes: &[u8], mut from: usize) -> Option<usize> {
    loop {
        let found = from + bun_highway::index_of_any_char(&bytes[from..], b"\x1b\xc2")?;
        if bytes[found] == 0x1B {
            return Some(found);
        }
        if bytes
            .get(found + 1)
            .is_some_and(|&next| next >= 0x90 && is_escape(u32::from(next)))
        {
            return Some(found);
        }
        from = found + 1;
    }
}

/// The width of UTF-8 text without its ANSI escape sequences.
pub fn utf8_width(input: &[u8]) -> usize {
    let mut at = 0;
    let mut width = 0;
    while at < input.len() {
        let escape = find_utf8_escape(input, at);
        width += utf8_run_width(&input[at..escape.unwrap_or(input.len())]);
        let Some(escape) = escape else { break };
        at = consume_ansi::<true, u8>(input, escape);
    }
    width
}

/// Adds the width of the run to `width`, and returns the index in the run of the first code point
/// that does not fit in `max_width`.
fn fit_utf8_run(run: &[u8], max_width: usize, width: &mut usize) -> Option<usize> {
    let mut at = 0;
    while at < run.len() {
        let (length, next) = if run[at] <= 0x7F {
            (1, latin1_scalar_width(run[at]))
        } else {
            let (code_point, length) = decode_wtf8(&run[at..]);
            (length, usize::from(code_point_width(code_point, false)))
        };
        if *width + next > max_width {
            return Some(at);
        }
        *width += next;
        at += length;
    }
    None
}

/// The length of the longest prefix of UTF-8 text that is at most `max_width` wide. Escape
/// sequences have no width and are part of the prefix. A code point is not split.
pub fn utf8_index_at_width(input: &[u8], max_width: usize) -> usize {
    let mut at = 0;
    let mut width = 0;
    while at < input.len() {
        let escape = find_utf8_escape(input, at);
        let run = &input[at..escape.unwrap_or(input.len())];
        if let Some(stop) = fit_utf8_run(run, max_width, &mut width) {
            return at + stop;
        }
        let Some(escape) = escape else { break };
        at = consume_ansi::<true, u8>(input, escape);
    }
    input.len()
}

/// The width of one code point as node's `GetColumnWidth` has it: East Asian Width, then emoji
/// presentation, then the categories without width. SOFT HYPHEN is 1.
#[inline]
fn width_alone(code_point: u32, ambiguous_as_wide: bool) -> usize {
    let packed = fused(code_point);
    if ambiguous_as_wide && packed & ALONE_AMBIGUOUS != 0 {
        return 2;
    }
    usize::from((packed >> ALONE_SHIFT) & 3)
}

/// The width with every code point measured alone, as node does, so that an emoji ZWJ sequence
/// counts each of its members.
pub fn per_code_point_width<T: Unit>(
    input: &[T],
    count_ansi: bool,
    ambiguous_as_wide: bool,
) -> usize {
    let mut at = 0;
    let mut width = 0;
    while at < input.len() {
        if !count_ansi && is_escape(input[at].value()) {
            at = consume_ansi::<false, T>(input, at);
            continue;
        }
        let (code_point, length) = code_point_at(input, at);
        width += width_alone(code_point, ambiguous_as_wide);
        at += length;
    }
    width
}

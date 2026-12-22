//! Grapheme cluster boundaries (UAX #29 with GB9c, the algorithm of uucode) as a table of every
//! state and pair of classes. Controls, CR and LF are the caller's: they always end a cluster.

use crate::width::fused;

/// The class of a code point, as the low bits of its table value hold it.
#[derive(Clone, Copy, PartialEq, Eq)]
struct Class(u8);

const OTHER: Class = Class(0);
const PREPEND: Class = Class(1);
const REGIONAL_INDICATOR: Class = Class(2);
const SPACING_MARK: Class = Class(3);
const L: Class = Class(4);
const V: Class = Class(5);
const T: Class = Class(6);
const LV: Class = Class(7);
const LVT: Class = Class(8);
const ZWJ: Class = Class(9);
const ZWNJ: Class = Class(10);
const EXTENDED_PICTOGRAPHIC: Class = Class(11);
const EMOJI_MODIFIER_BASE: Class = Class(12);
const EMOJI_MODIFIER: Class = Class(13);
const INDIC_EXTEND: Class = Class(14);
const INDIC_LINKER: Class = Class(15);
const INDIC_CONSONANT: Class = Class(16);
const CLASS_COUNT: u8 = 17;
const CLASS_MASK: u16 = 0x1F;

#[derive(Clone, Copy, PartialEq, Eq)]
struct State(u8);

const DEFAULT: State = State(0);
const IN_REGIONAL_INDICATOR: State = State(1);
const IN_EXTENDED_PICTOGRAPHIC: State = State(2);
const IN_INDIC_CONSONANT: State = State(3);
const IN_INDIC_LINKER: State = State(4);
const STATE_COUNT: u8 = 5;

const fn is(class: Class, other: Class) -> bool {
    class.0 == other.0
}

const fn is_indic_extend(class: Class) -> bool {
    is(class, INDIC_EXTEND) || is(class, ZWJ)
}

const fn is_extend(class: Class) -> bool {
    is(class, ZWNJ) || is(class, INDIC_EXTEND) || is(class, INDIC_LINKER)
}

const fn is_extended_pictographic(class: Class) -> bool {
    is(class, EXTENDED_PICTOGRAPHIC) || is(class, EMOJI_MODIFIER_BASE)
}

const fn continues_emoji(class: Class) -> bool {
    is_extend(class)
        || is(class, ZWJ)
        || is_extended_pictographic(class)
        || is(class, EMOJI_MODIFIER)
}

const fn continues_indic(class: Class) -> bool {
    is(class, INDIC_CONSONANT)
        || is(class, INDIC_LINKER)
        || is(class, INDIC_EXTEND)
        || is(class, ZWJ)
}

/// Whether there is a boundary between two code points of these classes, and the next state.
const fn decide(first: Class, second: Class, state: State) -> (bool, State) {
    let mut state = state;
    let expected = match state.0 {
        1 => is(first, REGIONAL_INDICATOR) && is(second, REGIONAL_INDICATOR),
        2 => continues_emoji(first) && continues_emoji(second),
        3 | 4 => continues_indic(first) && continues_indic(second),
        _ => true,
    };
    if !expected {
        state = DEFAULT;
    }

    if is(first, L) && (is(second, L) || is(second, V) || is(second, LV) || is(second, LVT)) {
        return (false, state);
    }
    if (is(first, LV) || is(first, V)) && (is(second, V) || is(second, T)) {
        return (false, state);
    }
    if (is(first, LVT) || is(first, T)) && is(second, T) {
        return (false, state);
    }
    if is(second, SPACING_MARK) || is(first, PREPEND) {
        return (false, state);
    }

    if is(first, INDIC_CONSONANT) {
        if is_indic_extend(second) {
            return (false, IN_INDIC_CONSONANT);
        }
        if is(second, INDIC_LINKER) {
            return (false, IN_INDIC_LINKER);
        }
    } else if state.0 == IN_INDIC_CONSONANT.0 {
        if is(second, INDIC_LINKER) {
            return (false, IN_INDIC_LINKER);
        }
        if is_indic_extend(second) {
            return (false, state);
        }
        state = DEFAULT;
    } else if state.0 == IN_INDIC_LINKER.0 {
        if is(second, INDIC_LINKER) || is_indic_extend(second) {
            return (false, state);
        }
        if is(second, INDIC_CONSONANT) {
            return (false, DEFAULT);
        }
        state = DEFAULT;
    }

    if is_extended_pictographic(first) {
        if is_extend(second) || is(second, ZWJ) {
            return (false, IN_EXTENDED_PICTOGRAPHIC);
        }
        if is(first, EMOJI_MODIFIER_BASE) && is(second, EMOJI_MODIFIER) {
            return (false, IN_EXTENDED_PICTOGRAPHIC);
        }
    } else if state.0 == IN_EXTENDED_PICTOGRAPHIC.0 {
        if (is_extend(first) || is(first, EMOJI_MODIFIER)) && (is_extend(second) || is(second, ZWJ))
        {
            return (false, state);
        }
        if is(first, ZWJ) && is_extended_pictographic(second) {
            return (false, DEFAULT);
        }
        state = DEFAULT;
    }

    if is(first, REGIONAL_INDICATOR) && is(second, REGIONAL_INDICATOR) {
        if state.0 == DEFAULT.0 {
            return (false, IN_REGIONAL_INDICATOR);
        }
        return (true, DEFAULT);
    }

    if is_extend(second) || is(second, ZWJ) {
        return (false, state);
    }
    (true, state)
}

const fn key(first: Class, second: Class, state: State) -> usize {
    state.0 as usize | ((first.0 as usize) << 3) | ((second.0 as usize) << 8)
}

static DECISIONS: [u8; 1 << 13] = {
    let mut table = [0; 1 << 13];
    let mut state = 0;
    while state < STATE_COUNT {
        let mut first = 0;
        while first < CLASS_COUNT {
            let mut second = 0;
            while second < CLASS_COUNT {
                let (is_break, next) = decide(Class(first), Class(second), State(state));
                table[key(Class(first), Class(second), State(state))] =
                    is_break as u8 | (next.0 << 1);
                second += 1;
            }
            first += 1;
        }
        state += 1;
    }
    table
};

/// What is carried from one pair of code points to the next.
#[derive(Clone, Copy)]
pub(crate) struct Segmenter(State);

impl Default for Segmenter {
    fn default() -> Self {
        Segmenter(DEFAULT)
    }
}

impl Segmenter {
    /// Whether a cluster ends between two code points, given by their table values. The pairs have
    /// to come in order.
    #[inline]
    pub(crate) fn breaks_packed(&mut self, first: u16, second: u16) -> bool {
        let first = Class((first & CLASS_MASK) as u8);
        let second = Class((second & CLASS_MASK) as u8);
        let value = DECISIONS[key(first, second, self.0)];
        self.0 = State(value >> 1);
        value & 1 != 0
    }

    #[inline]
    pub(crate) fn breaks(&mut self, first: u32, second: u32) -> bool {
        self.breaks_packed(fused(first), fused(second))
    }
}

const _: () = assert!(OTHER.0 == 0 && INDIC_CONSONANT.0 == CLASS_COUNT - 1);

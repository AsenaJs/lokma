//! The recognizer of ANSI escape sequences that width, strip and wrap share.
//!
//! It knows CSI (`ESC [`, final byte), OSC (`ESC ]`, BEL or ST), the control strings that end with
//! ST (`ESC P/X/^/_`), the two-byte escapes (`ESC 7`, `ESC c`, `ESC =`) and the nF designators
//! (`ESC ( B`), with their 8-bit C1 introducers. A sequence is aborted as VT500 and xterm abort it:
//! ESC starts a new one, CAN, SUB and C1 ST end it and are part of it.

use crate::unit::Unit;

/// Whether `unit` introduces an escape sequence.
#[inline]
pub(crate) fn is_escape(unit: u32) -> bool {
    matches!(unit, 0x1B | 0x90 | 0x98 | 0x9B | 0x9D | 0x9E | 0x9F)
}

/// Whether `unit` introduces an escape sequence or is C1 ST.
#[inline]
pub(crate) fn is_escape_or_st(unit: u32) -> bool {
    is_escape(unit) || unit == 0x9C
}

#[derive(Clone, Copy)]
enum State {
    Start,
    GotEsc,
    IgnoreNext,
    Csi,
    Osc,
    OscGotEsc,
    NeedSt,
    NeedStGotEsc,
}

#[inline]
fn position_from<T: Unit>(
    units: &[T],
    from: usize,
    is_wanted: impl Fn(u32) -> bool,
) -> Option<usize> {
    units[from..]
        .iter()
        .position(|unit| is_wanted(unit.value()))
        .map(|offset| from + offset)
}

/// Where the escape sequences that start at `start` end. It is `start` if there is none there.
/// Sequences that follow one another are consumed together.
///
/// With `UTF8` the units are UTF-8: a C1 control is `0xC2` and a second byte, a byte in
/// `0x80..=0xBF` alone is never a control, and an nF designator takes a whole code point.
pub(crate) fn consume_ansi<const UTF8: bool, T: Unit>(units: &[T], start: usize) -> usize {
    let end = units.len();
    let mut state = State::Start;
    let mut at = start;
    while at < end {
        let unit = units[at].value();
        match state {
            State::Start => match unit {
                0x1B => state = State::GotEsc,
                0x9B => state = State::Csi,
                0x9D => state = State::Osc,
                0x90 | 0x98 | 0x9E | 0x9F => state = State::NeedSt,
                0xC2 if UTF8 => {
                    if at + 1 == end {
                        return at;
                    }
                    state = match units[at + 1].value() {
                        0x9B => State::Csi,
                        0x9D => State::Osc,
                        0x90 | 0x98 | 0x9E | 0x9F => State::NeedSt,
                        _ => return at,
                    };
                    at += 1;
                }
                _ => return at,
            },
            State::OscGotEsc | State::NeedStGotEsc if unit == u32::from(b'\\') => {
                state = State::Start;
            }
            State::GotEsc | State::OscGotEsc | State::NeedStGotEsc => {
                state = match unit {
                    0x1B => State::GotEsc,
                    0x18 | 0x1A => State::Start,
                    0x5B => State::Csi,
                    0x5D => State::Osc,
                    0x50 | 0x58 | 0x5E | 0x5F => State::NeedSt,
                    0x20..=0x2F => State::IgnoreNext,
                    0x30..=0x7E => State::Start,
                    0x9C if !UTF8 => State::Start,
                    _ => return at,
                };
            }
            State::IgnoreNext => {
                if unit == 0x1B {
                    state = State::GotEsc;
                } else {
                    if UTF8 {
                        while at + 1 < end && units[at + 1].value() & 0xC0 == 0x80 {
                            at += 1;
                        }
                    }
                    state = State::Start;
                }
            }
            State::Csi => {
                let second = if UTF8 { 0xC2 } else { 0x9C };
                let Some(found) = position_from(units, at, |unit| {
                    (0x40..=0x7E).contains(&unit)
                        || matches!(unit, 0x1B | 0x18 | 0x1A)
                        || unit == second
                }) else {
                    return end;
                };
                at = found;
                if UTF8 && units[at].value() == 0xC2 {
                    if at + 1 == end {
                        return end;
                    }
                    at += 1;
                    if units[at].value() != 0x9C {
                        at += 1;
                        continue;
                    }
                }
                state = if units[found].value() == 0x1B {
                    State::GotEsc
                } else {
                    State::Start
                };
            }
            State::Osc | State::NeedSt => {
                let is_osc = matches!(state, State::Osc);
                let second = if UTF8 { 0xC2 } else { 0x9C };
                let Some(found) = position_from(units, at, |unit| {
                    matches!(unit, 0x1B | 0x18 | 0x1A) || unit == second || (is_osc && unit == 0x07)
                }) else {
                    return end;
                };
                at = found;
                if units[at].value() == 0x1B {
                    state = if is_osc {
                        State::OscGotEsc
                    } else {
                        State::NeedStGotEsc
                    };
                } else {
                    if UTF8 && units[at].value() == 0xC2 {
                        if at + 1 == end {
                            return end;
                        }
                        at += 1;
                        if units[at].value() != 0x9C {
                            at += 1;
                            continue;
                        }
                    }
                    state = State::Start;
                }
            }
        }
        at += 1;
    }
    end
}

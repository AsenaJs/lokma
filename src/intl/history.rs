//! The histories of all zones, for a system without zone files. `src/jsc/own_zones.rs` asks for them, after the system.
//!
//! `data/zone-histories.bin` is made by `generate-histories.ts` from tzdata of the IANA time zone database, which is in the
//! public domain. It is not packed: a small program has no reader of zstd, and that is much larger than the table. It has, one
//! after the other:
//!
//! | Part | What it has |
//! | --- | --- |
//! | Text | `tzdata` and its version, then the rules for the time after the last change, each once, one in a line, and an empty line |
//! | Zones | For each zone of `zones.txt` the number of its history: all low bytes, then all high ones, whose highest bit says that the name has an area and a place and is no link to another |
//! | Shifts | How many there are, and for each how much the offset grows, doubled, and 1 more if it is summer time after it |
//! | Histories | Each with the count of its changes, the number of its rule, and the offset before the first change, doubled, and 1 more for summer time. Then its changes |
//!
//! A change is an even number, twice that of its shift, and what the clocks showed right before it, as the difference from the
//! change before, or from 2^33 seconds before 1970: doubled quarters of an hour, or doubled seconds and 1 more. An odd number,
//! 1 more than a doubled count, stands for so many changes that are the same as earlier ones, and the number after it says how
//! far back they begin, over all histories.
//!
//! An offset is in seconds, doubled, or 1 less than its doubled size if it is negative. A number has 7 bits in a byte, the
//! lowest first, and the highest bit in all but the last byte.

use crate::tables;
use bun_time_zone::Zone;

static TABLE: &[u8] = include_bytes!("data/zone-histories.bin");

const QUARTER: i64 = 15 * 60;
const START: i64 = -(1 << 33);
/// In the high byte of the number of a zone's history.
const HAS_OWN_NAME: u8 = 1 << 7;

/// The parts of the table.
struct Histories {
    rules: &'static [u8],
    low: &'static [u8],
    high: &'static [u8],
    shifts: Vec<(i32, bool)>,
    rest: &'static [u8],
}

#[derive(Clone, Copy)]
struct Change {
    /// What the clocks showed right before it.
    clock: i64,
    /// How much the offset grows, and whether it is summer time after it.
    shift: (i32, bool),
}

/// A history, with the changes of all before it.
struct History<'a> {
    first: (i32, bool),
    changes: &'a [Change],
    rule: usize,
}

fn number(bytes: &mut &[u8]) -> Option<usize> {
    let mut value = 0;
    for shift in (0..63).step_by(7) {
        let (&part, rest) = bytes.split_first()?;
        *bytes = rest;
        value |= usize::from(part & 127) << shift;
        if part < 128 {
            return Some(value);
        }
    }
    None
}

/// An offset and whether it is summer time.
fn offset(bytes: &mut &[u8]) -> Option<(i32, bool)> {
    let value = number(bytes)?;
    let size = i32::try_from(value >> 2).ok()?;
    Some((
        if value & 2 != 0 { -size - 1 } else { size },
        value & 1 != 0,
    ))
}

impl Histories {
    /// `None` only for a table that is not sound, which the built-in one is.
    fn read() -> Option<Self> {
        let zones = tables::zones().1.len();
        let end = TABLE.windows(2).position(|pair| pair == b"\n\n")? + 2;
        let (rules, rest) = TABLE.split_at(end);
        let (low, rest) = rest.split_at_checked(zones)?;
        let (high, mut rest) = rest.split_at_checked(zones)?;
        let shifts = (0..number(&mut rest)?)
            .map(|_| offset(&mut rest))
            .collect::<Option<_>>()?;
        Some(Self {
            rules,
            low,
            high,
            shifts,
            rest,
        })
    }

    /// The number of the history of the zone in this line of `zones.txt`.
    fn history_of(&self, line: usize) -> usize {
        usize::from(self.low[line]) | usize::from(self.high[line] & !HAS_OWN_NAME) << 8
    }

    /// The first history that `is_wanted`, with its number.
    fn find(&self, is_wanted: impl Fn(usize, &History) -> bool) -> Option<(usize, Zone)> {
        let mut rest = self.rest;
        let mut all: Vec<Change> = Vec::new();
        for number_of_history in 0.. {
            let count = number(&mut rest)?;
            let rule = number(&mut rest)?;
            let first = offset(&mut rest)?;
            let begin = all.len();
            let mut clock = START;
            while all.len() < begin + count {
                let step = number(&mut rest)?;
                let value = number(&mut rest)?;
                if step & 1 != 0 {
                    let from = all.len().checked_sub(value)?;
                    for at in from..from + (step >> 1) {
                        all.push(*all.get(at)?);
                    }
                    clock = all.last()?.clock;
                } else {
                    let passed = (value >> 1) as i64;
                    clock += if value & 1 != 0 {
                        passed
                    } else {
                        passed * QUARTER
                    };
                    let &shift = self.shifts.get(step >> 1)?;
                    all.push(Change { clock, shift });
                }
            }
            let history = History {
                first,
                changes: &all[begin..],
                rule,
            };
            if is_wanted(number_of_history, &history) {
                return Some((number_of_history, self.zone(&history)?));
            }
        }
        None
    }

    fn zone(&self, history: &History) -> Option<Zone> {
        let mut offset = history.first.0;
        let changes = history.changes.iter().map(|&Change { clock, shift }| {
            let time = clock - i64::from(offset);
            offset += shift.0;
            (time, (offset, shift.1))
        });
        let rule = self
            .rules
            .split(|&byte| byte == b'\n')
            .nth(history.rule + 1)?;
        Zone::of_history(history.first, changes.collect(), rule)
    }
}

/// The zone with this name, in any case of letters.
pub fn zone_named(name: &[u8]) -> Option<Zone> {
    let line = crate::zone::line_of(name)?;
    let histories = Histories::read()?;
    let wanted = histories.history_of(line);
    histories
        .find(|history, _| history == wanted)
        .map(|(_, zone)| zone)
}

/// The name of the zone whose clocks have shown the same as those of `zone` since 1970, and will. It is the one that the
/// database has the zone under, no link to it.
pub fn name_of(zone: &Zone) -> Option<&'static str> {
    let histories = Histories::read()?;
    let line_of = |history| {
        (0..histories.low.len()).find(|&line| {
            histories.high[line] & HAS_OWN_NAME != 0 && histories.history_of(line) == history
        })
    };
    let (found, _) = histories.find(|history, own| {
        histories
            .zone(own)
            .is_some_and(|own| own.is_same_since_1970(zone))
            && line_of(history).is_some()
    })?;
    crate::zone::name_in_line(line_of(found)?)
}

//! The histories of all zones, for a system without zone files. `src/jsc/own_zones.rs` asks for them, after the system.
//!
//! `data/zone-histories.zst` is made by `generate-histories.ts` from tzdata of the IANA time zone database, which is in the
//! public domain. It is a zstd frame of bytes, one part after the other:
//!
//! | Part | What it has |
//! | --- | --- |
//! | Text | `tzdata` and its version, then the rules for the time after the last change, each once, one in a line, and an empty line |
//! | Zones | For each zone of `zones.txt` the number of its history: all low bytes, then all high ones, whose highest bit says that the name has an area and a place and is no link to another |
//! | Heads | For each history how many changes it has, the number of its rule, how many kinds of time, and the kinds: the one before the first change is the first. A kind is its offset from UTC in seconds, with its sign in the lowest bit, doubled, and 1 more for summer time |
//! | Kinds | For each change of each history, the kind of time after it |
//! | Times | For each change of each history, what the clocks showed right before it, as the difference from the change before it, or from 2^33 seconds before 1970: doubled quarters of an hour, or doubled seconds and 1 more |
//!
//! The number of a rule, the count of the kinds and a kind of a change are bytes, all other numbers have 7 bits in a byte, the
//! lowest first, and the highest bit in all but the last byte.

use crate::tables;
use bun_time_zone::Zone;

static FRAME: &[u8] = include_bytes!("data/zone-histories.zst");

const QUARTER: i64 = 15 * 60;
const START: i64 = -(1 << 33);
/// In the high byte of the number of a zone's history.
const HAS_OWN_NAME: u8 = 1 << 7;

/// The parts of the table.
struct Histories<'a> {
    rules: &'a [u8],
    low: &'a [u8],
    high: &'a [u8],
    heads: &'a [u8],
    kinds: &'a [u8],
    times: &'a [u8],
}

struct Head {
    changes: usize,
    rule: usize,
    kinds: Vec<(i32, bool)>,
}

fn byte(bytes: &mut &[u8]) -> Option<usize> {
    let (&first, rest) = bytes.split_first()?;
    *bytes = rest;
    Some(usize::from(first))
}

fn number(bytes: &mut &[u8]) -> Option<i64> {
    let mut value = 0;
    for shift in (0..63).step_by(7) {
        let part = byte(bytes)?;
        value |= (part as i64 & 127) << shift;
        if part < 128 {
            return Some(value);
        }
    }
    None
}

impl Head {
    fn read(bytes: &mut &[u8]) -> Option<Self> {
        let changes = usize::try_from(number(bytes)?).ok()?;
        let rule = byte(bytes)?;
        let mut kinds = Vec::new();
        for _ in 0..byte(bytes)? {
            let kind = number(bytes)?;
            let size = i32::try_from(kind >> 2).ok()?;
            let offset = if kind & 2 != 0 { -size - 1 } else { size };
            kinds.push((offset, kind & 1 != 0));
        }
        Some(Self {
            changes,
            rule,
            kinds,
        })
    }
}

impl<'a> Histories<'a> {
    /// `None` only for a table that is not sound, which the built-in one is.
    fn read(table: &'a [u8]) -> Option<Self> {
        let zones = tables::zones().1.len();
        let end = table.windows(2).position(|pair| pair == b"\n\n")? + 2;
        let (rules, rest) = table.split_at(end);
        let (low, rest) = rest.split_at_checked(zones)?;
        let (high, heads) = rest.split_at_checked(zones)?;
        let mut histories = Self {
            rules,
            low,
            high,
            heads,
            kinds: &[],
            times: &[],
        };
        let last = (0..zones).map(|line| histories.history_of(line)).max()?;
        let mut rest = heads;
        let mut changes = 0;
        for _ in 0..=last {
            changes += Head::read(&mut rest)?.changes;
        }
        histories.heads = &heads[..heads.len() - rest.len()];
        (histories.kinds, histories.times) = rest.split_at_checked(changes)?;
        Some(histories)
    }

    /// The number of the history of the zone in this line of `zones.txt`.
    fn history_of(&self, line: usize) -> usize {
        usize::from(self.low[line]) | usize::from(self.high[line] & !HAS_OWN_NAME) << 8
    }

    /// The first history that `is_wanted`, with its number.
    fn find(
        &self,
        is_wanted: impl Fn(usize, &dyn Fn() -> Option<Zone>) -> bool,
    ) -> Option<(usize, Zone)> {
        let (mut heads, mut kinds, mut times) = (self.heads, self.kinds, self.times);
        for history in 0.. {
            let head = Head::read(&mut heads)?;
            let (own, rest) = kinds.split_at_checked(head.changes)?;
            kinds = rest;
            let zone = || self.zone(&head, own, times);
            if is_wanted(history, &zone) {
                return Some((history, zone()?));
            }
            for _ in own {
                number(&mut times)?;
            }
        }
        None
    }

    fn zone(&self, head: &Head, kinds: &[u8], mut times: &[u8]) -> Option<Zone> {
        let &first = head.kinds.first()?;
        let mut clock = START;
        let mut before = first.0;
        let mut changes = Vec::with_capacity(kinds.len());
        for &kind in kinds {
            let passed = number(&mut times)?;
            clock += if passed & 1 != 0 {
                passed >> 1
            } else {
                (passed >> 1) * QUARTER
            };
            let &kind = head.kinds.get(usize::from(kind))?;
            changes.push((clock - i64::from(before), kind));
            before = kind.0;
        }
        let rule = self.rules.split(|&byte| byte == b'\n').nth(head.rule + 1)?;
        Zone::of_history(first, changes, rule)
    }
}

/// The zone with this name, in any case of letters.
pub fn zone_named(name: &[u8]) -> Option<Zone> {
    let line = crate::zone::line_of(name)?;
    let table = tables::unpack(FRAME)?;
    let histories = Histories::read(&table)?;
    let wanted = histories.history_of(line);
    histories
        .find(|history, _| history == wanted)
        .map(|(_, zone)| zone)
}

/// The name of the zone whose clocks have shown the same as those of `zone` since 1970, and will. It is the one that the
/// database has the zone under, no link to it.
pub fn name_of(zone: &Zone) -> Option<&'static str> {
    let table = tables::unpack(FRAME)?;
    let histories = Histories::read(&table)?;
    let line_of = |history| {
        (0..histories.low.len()).find(|&line| {
            histories.high[line] & HAS_OWN_NAME != 0 && histories.history_of(line) == history
        })
    };
    let (found, _) = histories.find(|history, own| {
        own().is_some_and(|own| own.is_same_since_1970(zone)) && line_of(history).is_some()
    })?;
    crate::zone::name_in_line(line_of(found)?)
}

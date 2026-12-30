//! Time zones from the files that the system keeps under `/usr/share/zoneinfo` (TZif, RFC 9636).
//!
//! No I/O and no engine: the caller reads the file. Times are seconds since 1970, offsets are seconds east of UTC.

#![forbid(unsafe_code)]

#[cfg(test)]
mod tests;

const DAY: i64 = 24 * 60 * 60;

/// The history of one zone, and the rule for the time after it.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Zone {
    /// The offset before the first change.
    first: i32,
    /// If that offset is the one of summer time.
    first_summer: bool,
    /// From when on which offset holds, in ascending order.
    changes: Vec<(i64, i32)>,
    /// For each change, if the offset after it is the one of summer time.
    summers: Vec<bool>,
    rule: Option<Rule>,
    /// Answers in the place of everything above.
    source: Option<Given>,
}

/// A history that is not kept here, such as that of data which replace those of the system.
pub trait Source: Send + Sync {
    /// The seconds that clocks were ahead of UTC at `time`.
    fn offset_at(&self, time: i64) -> i32;
    fn is_summer_at(&self, time: i64) -> bool;
    /// The first time after `time` at which the offset or the kind of time may change.
    fn change_after(&self, time: i64) -> Option<i64>;
    /// The last time before `time` at which the offset or the kind of time may have changed.
    fn change_before(&self, time: i64) -> Option<i64>;
}

/// One source is the same zone only as itself.
#[derive(Clone, Copy)]
struct Given(&'static dyn Source);

impl PartialEq for Given {
    fn eq(&self, other: &Self) -> bool {
        core::ptr::addr_eq(self.0, other.0)
    }
}

impl Eq for Given {}

impl core::fmt::Debug for Given {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.write_str("Source")
    }
}

/// The last line of a zone file: a `TZ` string of POSIX with the extensions of RFC 9636.
#[derive(Debug, Clone, PartialEq, Eq)]
struct Rule {
    standard: i32,
    summer: Option<Summer>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct Summer {
    offset: i32,
    start: Moment,
    end: Moment,
}

/// A day of every year and the seconds from its midnight, which can be negative or belong to a later day.
#[derive(Debug, Clone, PartialEq, Eq)]
struct Moment {
    day: DayOfYear,
    time: i32,
}

#[derive(Debug, Clone, PartialEq, Eq)]
enum DayOfYear {
    /// 1 to 365, February 29 is never counted.
    WithoutLeapDay(i64),
    /// 0 to 365.
    Counted(i64),
    /// `week` 5 is the last one of the month, `weekday` 0 is Sunday.
    Weekday { month: i64, week: i64, weekday: i64 },
}

impl Zone {
    pub const UTC: Self = Self {
        first: 0,
        first_summer: false,
        changes: Vec::new(),
        summers: Vec::new(),
        rule: None,
        source: None,
    };

    /// A zone that asks `source` for everything.
    pub fn of_source(source: &'static dyn Source) -> Self {
        Self {
            source: Some(Given(source)),
            ..Self::UTC
        }
    }

    /// `None` if `bytes` is not a complete zone file.
    pub fn parse(bytes: &[u8]) -> Option<Self> {
        let (old, rest) = Block::split(bytes, 4)?;
        if old.version == 0 {
            return old.zone(None);
        }
        let (block, footer) = Block::split(rest, 8)?;
        let line = footer.strip_prefix(b"\n")?;
        let text = &line[..count(line, |byte| byte != b'\n')];
        (text.len() < line.len()).then_some(())?;
        let rule = if text.is_empty() {
            None
        } else {
            Some(Rule::parse(text)?)
        };
        block.zone(rule)
    }

    /// A zone from its parts: the offset and whether it is summer time, before the first change and after each one, and the
    /// last line of a zone file. `None` if `rule` is no such line.
    pub fn of_history(first: (i32, bool), changes: Vec<(i64, (i32, bool))>, rule: &[u8]) -> Option<Self> {
        let rule = if rule.is_empty() { None } else { Some(Rule::parse(rule)?) };
        Some(Self {
            first: first.0,
            first_summer: first.1,
            summers: changes.iter().map(|&(_, (_, is_summer))| is_summer).collect(),
            changes: changes.into_iter().map(|(from, (offset, _))| (from, offset)).collect(),
            rule,
            source: None,
        })
    }

    /// Whether the zone has never had another time than UTC.
    pub fn is_utc(&self) -> bool {
        let is_always_zero = |rule: &Rule| rule.standard == 0 && rule.summer.is_none();
        self.first == 0 && self.changes.is_empty() && self.rule.as_ref().is_none_or(is_always_zero)
    }

    /// Whether the clocks of both have shown the same since 1970, and will. One of them can have as changes what the other
    /// one has as its rule.
    pub fn is_same_since_1970(&self, other: &Self) -> bool {
        let is_same_at = |time: i64| {
            self.offset_at(time) == other.offset_at(time) && self.is_summer_at(time) == other.is_summer_at(time)
        };
        let changes = || self.changes.iter().chain(&other.changes).map(|&(from, _)| from);
        self.rule == other.rule && is_same_at(0) && changes().filter(|&from| from > 0).all(|from| is_same_at(from) && is_same_at(from - 1))
    }

    /// A zone that is only a rule: a `TZ` string of POSIX. As for the C library, a name of summer time without dates has
    /// those of the United States. One that is always at UTC is `UTC`. `None` if `text` is no such rule.
    pub fn of_rule(text: &[u8]) -> Option<Self> {
        let rule = Rule::parse(text)
            .or_else(|| Rule::parse(&[text, b",M3.2.0,M11.1.0"].concat()))?;
        if rule.standard == 0 && rule.summer.is_none() {
            return Some(Self::UTC);
        }
        Some(Self {
            first: rule.standard,
            rule: Some(rule),
            ..Self::UTC
        })
    }

    /// The seconds that clocks were ahead of UTC at `time`.
    pub fn offset_at(&self, time: i64) -> i32 {
        if let Some(Given(source)) = self.source {
            return source.offset_at(time);
        }
        let past = self.changes.partition_point(|&(from, _)| from <= time);
        match &self.rule {
            Some(rule) if past == self.changes.len() => rule.offset_at(time),
            _ => past
                .checked_sub(1)
                .map_or(self.first, |last| self.changes[last].1),
        }
    }

    /// Whether the zone file calls the time at `time` summer time.
    pub fn is_summer_at(&self, time: i64) -> bool {
        if let Some(Given(source)) = self.source {
            return source.is_summer_at(time);
        }
        let past = self.changes.partition_point(|&(from, _)| from <= time);
        match &self.rule {
            Some(rule) if past == self.changes.len() => rule.is_summer_at(time),
            _ => past
                .checked_sub(1)
                .map_or(self.first_summer, |last| self.summers[last]),
        }
    }

    /// The time at which clocks showed `local`. If they showed it twice it is the first time, and if they skipped it, the
    /// time is as far after the change as `local` is.
    pub fn time_of_local(&self, local: i64) -> i64 {
        let [before, after] = [local.saturating_sub(DAY), local.saturating_add(DAY)]
            .map(|time| i64::from(self.offset_at(time)));
        let fits = |offset: i64| i64::from(self.offset_at(local.saturating_sub(offset))) == offset;
        let is_after = before != after && !fits(before) && fits(after);
        local.saturating_sub(if is_after { after } else { before })
    }

    /// The offsets with which clocks showed `local`, the one of the earlier time first. Both are `None` if the clocks
    /// skipped it.
    pub fn offsets_of_local(&self, local: i64) -> [Option<i32>; 2] {
        let start = self.offset_at(local.saturating_sub(2 * DAY));
        let after_changes = self.changes_around_local(local).map(|change| self.offset_at(change));
        let (mut most, mut least) = (None, None);
        for offset in core::iter::once(start).chain(after_changes) {
            if self.offset_at(local.saturating_sub(i64::from(offset))) == offset {
                most = most.max(Some(offset));
                least = Some(least.map_or(offset, |least: i32| least.min(offset)));
            }
        }
        [most, least.filter(|&least| Some(least) != most)]
    }

    /// The change at which clocks skipped `local`: its time, the offset before it and the one after it.
    pub fn gap_of_local(&self, local: i64) -> Option<(i64, i32, i32)> {
        self.changes_around_local(local).find_map(|change| {
            let before = self.offset_at(change.saturating_sub(1));
            let after = self.offset_at(change);
            let skipped = change.saturating_add(i64::from(before))..change.saturating_add(i64::from(after));
            skipped.contains(&local).then_some((change, before, after))
        })
    }

    /// The changes that can decide what clocks showed at `local`, in ascending order. No offset is as large as two days.
    fn changes_around_local(&self, local: i64) -> impl Iterator<Item = i64> + '_ {
        let end = local.saturating_add(2 * DAY);
        let first = self.change_after(local.saturating_sub(2 * DAY));
        core::iter::successors(first, |&change| self.change_after(change))
            .take_while(move |&change| change <= end)
    }

    fn is_change(&self, time: i64) -> bool {
        self.offset_at(time) != self.offset_at(time.saturating_sub(1))
    }

    /// The changes that the rule makes in the years around `time`.
    fn rule_changes_around(&self, time: i64) -> impl Iterator<Item = i64> + '_ {
        let summer = self.rule.as_ref().and_then(|rule| Some((rule.standard, rule.summer.as_ref()?)));
        let year = Date::of_day(time.div_euclid(DAY)).year;
        let last = self.changes.last().map_or(i64::MIN, |&(from, _)| from);
        summer
            .into_iter()
            .flat_map(move |(standard, summer)| {
                (year - 2..=year + 2).flat_map(move |year| {
                    [
                        summer.start.in_year(year) - i64::from(standard),
                        summer.end.in_year(year) - i64::from(summer.offset),
                    ]
                })
            })
            .filter(move |&change| change > last && self.is_change(change))
    }

    /// The first time after `time` at which the offset changes.
    pub fn change_after(&self, time: i64) -> Option<i64> {
        if let Some(Given(source)) = self.source {
            return core::iter::successors(source.change_after(time), |&change| source.change_after(change))
                .find(|&change| self.is_change(change));
        }
        let next = self.changes.partition_point(|&(from, _)| from <= time);
        let from_file = self.changes[next..]
            .iter()
            .map(|&(from, _)| from)
            .find(|&from| self.is_change(from));
        from_file.or_else(|| {
            let last = self.changes.last().map_or(time, |&(from, _)| from.max(time));
            self.rule_changes_around(last)
                .filter(|&change| change > time)
                .min()
        })
    }

    /// The last time before `time` at which the offset changed.
    pub fn change_before(&self, time: i64) -> Option<i64> {
        if let Some(Given(source)) = self.source {
            return core::iter::successors(source.change_before(time), |&change| source.change_before(change))
                .find(|&change| self.is_change(change));
        }
        let from_rule = self
            .rule_changes_around(time)
            .filter(|&change| change < time)
            .max();
        from_rule.or_else(|| {
            let past = self.changes.partition_point(|&(from, _)| from < time);
            self.changes[..past]
                .iter()
                .rev()
                .map(|&(from, _)| from)
                .find(|&from| self.is_change(from))
        })
    }
}

/// One of the two parts of a zone file. The first has times of 4 bytes, for programs from before the second.
struct Block<'a> {
    version: u8,
    time_size: usize,
    times: &'a [u8],
    kinds: &'a [u8],
    /// Six bytes for each kind: the offset, if it is summer time, and where its abbreviation is.
    records: &'a [u8],
}

fn take<'a>(bytes: &mut &'a [u8], length: usize) -> Option<&'a [u8]> {
    let (taken, rest) = bytes.split_at_checked(length)?;
    *bytes = rest;
    Some(taken)
}

impl<'a> Block<'a> {
    fn split(mut bytes: &'a [u8], time_size: usize) -> Option<(Self, &'a [u8])> {
        let header = take(&mut bytes, 44)?;
        if !header.starts_with(b"TZif") {
            return None;
        }
        let mut counts = [0usize; 6];
        for (count, field) in counts.iter_mut().zip(header[20..].chunks_exact(4)) {
            *count = usize::try_from(u32::from_be_bytes(field.try_into().ok()?)).ok()?;
        }
        let [universal, standard, leaps, changes, kinds, letters] = counts;
        let block = Self {
            version: header[4],
            time_size,
            times: take(&mut bytes, changes.checked_mul(time_size)?)?,
            kinds: take(&mut bytes, changes)?,
            records: take(&mut bytes, kinds.checked_mul(6)?)?,
        };
        take(&mut bytes, letters)?;
        take(&mut bytes, leaps.checked_mul(time_size + 4)?)?;
        take(&mut bytes, standard)?;
        take(&mut bytes, universal)?;
        Some((block, bytes))
    }

    fn offset_of(&self, kind: usize) -> Option<i32> {
        let record = self.records.chunks_exact(6).nth(kind)?;
        Some(i32::from_be_bytes(record[..4].try_into().ok()?))
    }

    fn zone(&self, rule: Option<Rule>) -> Option<Zone> {
        let mut changes = Vec::with_capacity(self.kinds.len());
        let mut summers = Vec::with_capacity(self.kinds.len());
        for (time, &kind) in self.times.chunks_exact(self.time_size).zip(self.kinds) {
            let time = match *time {
                [a, b, c, d] => i64::from(i32::from_be_bytes([a, b, c, d])),
                _ => i64::from_be_bytes(time.try_into().ok()?),
            };
            changes.push((time, self.offset_of(usize::from(kind))?));
            summers.push(self.records.chunks_exact(6).nth(usize::from(kind))?[4] != 0);
        }
        changes.is_sorted_by_key(|&(from, _)| from).then_some(())?;
        Some(Zone {
            first: self.offset_of(0)?,
            first_summer: self.records.get(4).is_some_and(|&flag| flag != 0),
            changes,
            summers,
            rule,
            source: None,
        })
    }
}

impl Rule {
    fn parse(mut text: &[u8]) -> Option<Self> {
        let text = &mut text;
        skip_name(text)?;
        let standard = -signed_time(text)?;
        if text.is_empty() {
            return Some(Self {
                standard,
                summer: None,
            });
        }
        skip_name(text)?;
        let offset = if text.first() == Some(&b',') {
            standard + 60 * 60
        } else {
            -signed_time(text)?
        };
        let start = Moment::parse(text)?;
        let end = Moment::parse(text)?;
        text.is_empty().then_some(Self {
            standard,
            summer: Some(Summer { offset, start, end }),
        })
    }

    fn offset_at(&self, time: i64) -> i32 {
        match &self.summer {
            Some(summer) if self.is_summer_at(time) => summer.offset,
            _ => self.standard,
        }
    }

    fn is_summer_at(&self, time: i64) -> bool {
        let Some(summer) = &self.summer else {
            return false;
        };
        let year = Date::of_day((time + i64::from(self.standard)).div_euclid(DAY)).year;
        let start = summer.start.in_year(year) - i64::from(self.standard);
        let end = summer.end.in_year(year) - i64::from(summer.offset);
        if start < end {
            (start..end).contains(&time)
        } else {
            !(end..start).contains(&time)
        }
    }
}

/// How many bytes at the start of `text` are such that `is_wanted`.
fn count(text: &[u8], is_wanted: impl Fn(u8) -> bool) -> usize {
    text.iter().take_while(|&&byte| is_wanted(byte)).count()
}

/// Letters, or anything between `<` and `>`.
fn skip_name(text: &mut &[u8]) -> Option<()> {
    let length = if text.first() == Some(&b'<') {
        count(text, |byte| byte != b'>') + 1
    } else {
        count(text, |byte| byte.is_ascii_alphabetic())
    };
    (length >= 3).then_some(())?;
    take(text, length).map(|_| ())
}

fn number(text: &mut &[u8]) -> Option<i32> {
    let length = count(text, |byte| byte.is_ascii_digit());
    (1..=3).contains(&length).then_some(())?;
    let digits = take(text, length)?;
    Some(
        digits
            .iter()
            .fold(0, |sum, &digit| sum * 10 + i32::from(digit - b'0')),
    )
}

fn skip(text: &mut &[u8], byte: u8) -> bool {
    let is_there = text.first() == Some(&byte);
    if is_there {
        *text = &text[1..];
    }
    is_there
}

/// `hh[:mm[:ss]]` with a sign, in seconds.
fn signed_time(text: &mut &[u8]) -> Option<i32> {
    let is_negative = skip(text, b'-');
    if !is_negative {
        skip(text, b'+');
    }
    let mut seconds = number(text)? * 3600;
    if skip(text, b':') {
        seconds += number(text)? * 60;
        if skip(text, b':') {
            seconds += number(text)?;
        }
    }
    Some(if is_negative { -seconds } else { seconds })
}

impl Moment {
    /// `,date[/time]`, two o'clock if there is no time.
    fn parse(text: &mut &[u8]) -> Option<Self> {
        skip(text, b',').then_some(())?;
        let day = if skip(text, b'M') {
            let month = i64::from(number(text)?);
            skip(text, b'.').then_some(())?;
            let week = i64::from(number(text)?);
            skip(text, b'.').then_some(())?;
            let weekday = i64::from(number(text)?);
            ((1..=12).contains(&month) && (1..=5).contains(&week) && weekday < 7).then_some(())?;
            DayOfYear::Weekday {
                month,
                week,
                weekday,
            }
        } else if skip(text, b'J') {
            DayOfYear::WithoutLeapDay(i64::from(number(text)?))
        } else {
            DayOfYear::Counted(i64::from(number(text)?))
        };
        let time = if skip(text, b'/') {
            signed_time(text)?
        } else {
            2 * 3600
        };
        Some(Self { day, time })
    }

    /// In seconds that clocks show, as if they never changed.
    fn in_year(&self, year: i64) -> i64 {
        let day_of = |month, day| Date { year, month, day }.days();
        let day = match self.day {
            DayOfYear::Counted(day) => day_of(1, 1) + day,
            DayOfYear::WithoutLeapDay(day) => {
                let is_leap = day_of(3, 1) - day_of(2, 1) == 29;
                day_of(1, 1) + day - 1 + i64::from(is_leap && day >= 60)
            }
            DayOfYear::Weekday {
                month,
                week,
                weekday,
            } => {
                let first = day_of(month, 1);
                let next = if month == 12 {
                    Date {
                        year: year + 1,
                        month: 1,
                        day: 1,
                    }
                    .days()
                } else {
                    day_of(month + 1, 1)
                };
                let day = first + (weekday - weekday_of_day(first)).rem_euclid(7) + (week - 1) * 7;
                if day >= next { day - 7 } else { day }
            }
        };
        day * DAY + i64::from(self.time)
    }
}

/// 0 is Sunday. `days` counts from 1970-01-01.
pub fn weekday_of_day(days: i64) -> i64 {
    (days + 4).rem_euclid(7)
}

/// A day of the Gregorian calendar, also for the time before there was one.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Date {
    pub year: i64,
    /// 1 to 12.
    pub month: i64,
    pub day: i64,
}

/// Days from 0000-03-01 to 1970-01-01.
const EPOCH: i64 = 719_468;
/// Days of 400 years.
const ERA: i64 = 146_097;

impl Date {
    /// Counts years from March, so that the leap day is the last day of a year.
    pub fn of_day(days: i64) -> Self {
        let days = days + EPOCH;
        let era = days.div_euclid(ERA);
        let day_of_era = days.rem_euclid(ERA);
        let year_of_era =
            (day_of_era - day_of_era / 1460 + day_of_era / 36_524 - day_of_era / 146_096) / 365;
        let day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
        let from_march = (5 * day_of_year + 2) / 153;
        let month = if from_march < 10 {
            from_march + 3
        } else {
            from_march - 9
        };
        Self {
            year: year_of_era + era * 400 + i64::from(month <= 2),
            month,
            day: day_of_year - (153 * from_march + 2) / 5 + 1,
        }
    }

    /// Days since 1970-01-01. A `month` or `day` beyond its range counts on into the next month or year.
    pub fn days(self) -> i64 {
        let months = self.year * 12 + self.month - 1 - 2;
        let (year, from_march) = (months.div_euclid(12), months.rem_euclid(12));
        let era = year.div_euclid(400);
        let year_of_era = year.rem_euclid(400);
        let day_of_year = (153 * from_march + 2) / 5 + self.day - 1;
        era * ERA + year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year - EPOCH
    }
}

/// If `name` can be that of a zone file: parts of letters, digits, `_`, `+` and `-` with one `/` between them. Such a name
/// does not lead out of the folder.
pub fn is_name(name: &[u8]) -> bool {
    let mut before = b'/';
    let is_allowed = name.iter().all(|&byte| {
        let is_separator = byte == b'/';
        let is_allowed = if is_separator {
            before != b'/'
        } else {
            byte.is_ascii_alphanumeric() || matches!(byte, b'_' | b'+' | b'-')
        };
        before = byte;
        is_allowed
    });
    is_allowed && before != b'/'
}

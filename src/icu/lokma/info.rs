//! What `Intl.Locale` takes from ICU: likely subtags and what a locale prefers.

use super::locale::{self, item_text, to_icu};
use super::text::{owned, to_text, utf16_string};
use super::{Failed, run};
use crate::common::charstr::decimal;
use crate::common::locid::Locale;
use crate::common::loclikely::{
    ulocimp_add_likely_subtags, ulocimp_get_region_for_supplemental_data, ulocimp_minimize_subtags,
};
use crate::common::locresdata::uloc_get_character_orientation;
use crate::common::memory::{try_collect, try_concat, try_push, try_to_vec};
use crate::common::sorting::sort_in_place;
use crate::common::uenum::{Item, StringEnumeration};
use crate::common::unicode::uloc::ULOC_LAYOUT_RTL;
use crate::common::uloc_keytype::ulocimp_to_bcp_type;
use crate::common::uloc_tag::ulocimp_to_language_tag_to;
use crate::common::uresbund::ures_open;
use crate::common::utypes::{U_UNSUPPORTED_ERROR, UErrorCode};
use crate::i18n::calendar::{Calendar, CalendarType};
use crate::i18n::dtptngen::DateTimePatternGenerator;
use crate::i18n::numsys::NumberingSystem;
use crate::i18n::timezone::{TZEnumeration, TimeZone};
use crate::i18n::ucol_res;

pub const CALENDARS: u8 = 0;
pub const COLLATIONS: u8 = 1;
pub const HOUR_CYCLES: u8 = 2;
pub const NUMBERING_SYSTEMS: u8 = 3;
pub const TIME_ZONES: u8 = 4;
pub const TEXT_DIRECTION: u8 = 5;
/// The first day of the week, then the days of the weekend. Monday is 1.
pub const WEEK: u8 = 6;

/// `tag` with the likely subtags added, or as few as give the same.
pub fn likely(tag: &str, is_minimized: bool) -> Result<String, Failed> {
    run(|| {
        let id = to_icu(tag)?;
        let id = if is_minimized { ulocimp_minimize_subtags(&id)? } else { ulocimp_add_likely_subtags(&id)? };
        let mut result = Vec::new();
        ulocimp_to_language_tag_to(&id, &mut result)?;
        Ok(to_text(result))
    })
}

/// What the language writes between hours and minutes of a duration. For digits other than `latn` only what the data
/// of the language say counts, not what every language inherits from the root.
pub fn time_separator(id: u32) -> Result<Vec<u16>, Failed> {
    run(|| {
        let entry = locale::entry(id).ok_or(U_UNSUPPORTED_ERROR)?;
        let path = try_concat(&[b"NumberElements/", entry.numbering.as_bytes(), b"/symbols/timeSeparator"])?;
        let read = |locale: &[u8]| -> Result<Option<Vec<u16>>, UErrorCode> {
            let found = ures_open(None, locale)?.get_string_by_key_with_fallback(&path);
            found.ok().map(|separator| try_collect(separator.units().iter())).transpose()
        };
        let found = read(Locale::new(Some(entry.icu)).get_base_name())?;
        let is_inherited = entry.numbering != "latn" && found == read(b"root")?;
        match found.filter(|_| !is_inherited) {
            Some(separator) => Ok(separator),
            None => try_to_vec(&[u16::from(b':')]),
        }
    })
}

fn names(mut values: impl StringEnumeration, key: &[u8]) -> Result<Vec<String>, UErrorCode> {
    let mut result = Vec::new();
    while let Some(item) = values.next()? {
        if let Item::Chars(name) = item {
            let bcp = ulocimp_to_bcp_type(key, name.to_bytes());
            try_push(&mut result, owned(bcp.unwrap_or(name).to_str().unwrap_or_default())?)?;
        }
    }
    Ok(result)
}

/// The zones of `Intl.supportedValuesOf("timeZone")` where files replace the ones that `bun_intl` lists: every one that is not
/// another name of one, under the name that IANA prefers.
pub fn zones() -> Result<Vec<String>, Failed> {
    run(|| {
        let mut zones = TZEnumeration::canonical()?;
        let mut result = Vec::new();
        try_push(&mut result, owned("UTC")?)?;
        while let Some(item) = zones.next()? {
            let id: Vec<u16> = try_collect(item_text(item)?.encode_utf16())?;
            let name = utf16_string(&TimeZone::get_iana_id(&id)?)?;
            let has_offset = name.starts_with("Etc/GMT+") || name.starts_with("Etc/GMT-");
            if has_offset || (name.contains('/') && !name.starts_with("Etc/") && !name.starts_with("SystemV/")) {
                try_push(&mut result, name)?;
            }
        }
        sort_in_place(&mut result);
        result.dedup();
        Ok(result)
    })
}

/// The history of one zone of the data.
pub struct ZoneRules(TimeZone);

impl ZoneRules {
    /// The offset from UTC in seconds at `time` in seconds since 1970, and whether it is summer time.
    pub fn offset_at(&self, time: i64) -> (i32, bool) {
        let rule = self.0.get_offset(millis(time), false);
        rule.map_or((0, false), |rule| (rule.raw_offset.wrapping_add(rule.dst_savings) / 1000, rule.dst_savings != 0))
    }

    pub fn change_after(&self, time: i64) -> Option<i64> {
        let change = self.0.get_next_transition(millis(time))?;
        Some((change.time / 1000.0).floor() as i64).filter(|&change| change > time && change <= LAST)
    }

    pub fn change_before(&self, time: i64) -> Option<i64> {
        let change = self.0.get_previous_transition(millis(time), false)?;
        Some((change.time / 1000.0).floor() as i64).filter(|&change| change < time && change >= -LAST)
    }
}

/// `Date` knows no time further from 1970, in seconds.
const LAST: i64 = 8_640_000_000_000;

fn millis(time: i64) -> f64 {
    time.clamp(-LAST, LAST) as f64 * 1000.0
}

/// The zone with this name, in any case of letters, and its name as the data write it. `None` if the data have none.
pub fn zone_rules(name: &[u8]) -> Result<Option<(String, ZoneRules)>, Failed> {
    run(|| {
        let mut names = TZEnumeration::all()?;
        while let Some(item) = names.next()? {
            let spelled = item_text(item)?;
            if !spelled.as_bytes().eq_ignore_ascii_case(name) {
                continue;
            }
            let id: Vec<u16> = try_collect(spelled.encode_utf16())?;
            let zone = TimeZone::create_time_zone(&id);
            let is_known = matches!(zone, TimeZone::Olson(_));
            let spelled = owned(&spelled)?;
            return Ok(is_known.then(|| (spelled, ZoneRules(zone))));
        }
        Ok(None)
    })
}

/// Whether the data have a zone or another name of one that is `name` without regard to case.
pub fn has_zone(name: &[u8]) -> Result<bool, Failed> {
    run(|| {
        let mut names = TZEnumeration::all()?;
        while let Some(item) = names.next()? {
            if item_text(item)?.as_bytes().eq_ignore_ascii_case(name) {
                return Ok(true);
            }
        }
        Ok(false)
    })
}

/// The IANA name of the zone that `name` stands for, if the data keep that zone by another name than `name`.
pub fn zone_of_alias(name: &str) -> Result<Option<String>, Failed> {
    run(|| {
        let id: Vec<u16> = try_collect(name.encode_utf16())?;
        match TimeZone::get_canonical_id(&id) {
            Ok(kept) if *kept != id[..] => Ok(Some(utf16_string(&TimeZone::get_iana_id(&kept)?)?)),
            _ => Ok(None),
        }
    })
}

fn one(value: &str) -> Result<Vec<String>, UErrorCode> {
    let mut result = Vec::new();
    try_push(&mut result, owned(value)?)?;
    Ok(result)
}

/// What the locale of `tag` prefers.
pub fn preferences(tag: &str, what: u8) -> Result<Vec<String>, Failed> {
    run(|| {
        let id = to_icu(tag)?;
        let locale = Locale::new(Some(&id));
        Ok(match what {
            CALENDARS => names(CalendarType::keyword_values_for_locale(&id, true)?, b"calendar")?,
            COLLATIONS => {
                let mut result = names(ucol_res::keyword_values_for_locale(&id)?, b"collation")?;
                result.retain(|name| name != "standard" && name != "search");
                sort_in_place(&mut result);
                result
            }
            HOUR_CYCLES => {
                NumberingSystem::create_instance_for_locale(&locale)?;
                let generator = DateTimePatternGenerator::create_instance(&locale)?;
                let pattern = generator.get_best_pattern(&[u16::from(b'j')], Default::default())?;
                let mut quoted = false;
                let cycle = pattern.iter().find_map(|&unit| {
                    quoted ^= unit == u16::from(b'\'');
                    match u8::try_from(unit).ok().filter(|_| !quoted)? {
                        b'K' => Some("h11"),
                        b'h' => Some("h12"),
                        b'H' => Some("h23"),
                        b'k' => Some("h24"),
                        _ => None,
                    }
                });
                one(cycle.ok_or(U_UNSUPPORTED_ERROR)?)?
            }
            NUMBERING_SYSTEMS => {
                let system = NumberingSystem::create_instance_for_locale(&locale)?;
                one(system.get_name_c_str().to_str().unwrap_or_default())?
            }
            TIME_ZONES => {
                let region = ulocimp_get_region_for_supplemental_data(&id, false)?;
                let mut zones = TZEnumeration::canonical()?.in_region(&region)?;
                let mut result = Vec::new();
                while let Some(item) = zones.next()? {
                    try_push(&mut result, item_text(item)?)?;
                }
                sort_in_place(&mut result);
                result
            }
            TEXT_DIRECTION => {
                let is_right_to_left = uloc_get_character_orientation(&id)? == ULOC_LAYOUT_RTL;
                one(if is_right_to_left { "rtl" } else { "ltr" })?
            }
            WEEK => {
                let calendar = Calendar::for_locale(None, &locale)?;
                let from_sunday = |day: i32| if day == 1 { 7 } else { day - 1 };
                let number = |day: i32| owned(std::str::from_utf8(&decimal(from_sunday(day).into())).unwrap_or_default());
                let mut result = Vec::new();
                try_push(&mut result, number(calendar.first_day_of_week())?)?;
                for day in (2..=7).chain([1]).filter(|&day| !matches!(calendar.day_of_week_type(day), 0 | 2)) {
                    try_push(&mut result, number(day)?)?;
                }
                result
            }
            _ => return Err(U_UNSUPPORTED_ERROR),
        })
    })
}

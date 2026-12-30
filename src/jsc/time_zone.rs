//! Time zones by name, from `own_zones.rs`, or from the zone files of the system for a zone that the program does not carry.
//!
//! A `TimeZoneID` counts the zones in the order in which they were asked for. The zones stay for as long as the process
//! runs. `Date` comes here for a zone of the process that is carried, and asks the C library for any other one. The zone of
//! the process is the one that the C library would take, also where `TZ` is a POSIX rule and names no file.

use bun_core::strings;
use bun_paths::Path;
use bun_sys::{Fd, File};
use bun_threading::RwLock;
use bun_time_zone::{Date, Zone, is_name, weekday_of_day};

use crate::{GregorianDateTime, own_zones};

const DAY: i64 = 24 * 60 * 60;
/// `Date` knows no time further from 1970, in milliseconds.
const LAST: i64 = 8_640_000_000_000_000;

const FOLDER: &[u8] = if cfg!(target_vendor = "apple") {
    b"/var/db/timezone/zoneinfo"
} else {
    b"/usr/share/zoneinfo"
};
const SYSTEM_ZONE: &[u8] = b"/etc/localtime";

/// Other spellings of all files, and files that name no zone.
const NOT_ZONES: [&[u8]; 5] = [b"posix", b"right", b"posixrules", b"localtime", b"factory"];
/// What `TZ` may hold that the zone of the process is called `UTC` for, as ICU names its default zone.
const SPELLINGS_OF_UTC: [&[u8]; 7] = [b"Etc/UTC", b"GMT", b"Etc/GMT", b"Zulu", b"Etc/Zulu", b"UCT", b"Etc/UCT"];
/// These work without files too.
const UTC_NAMES: [&[u8]; 6] = [b"utc", b"z", b"gmt", b"etc/utc", b"etc/gmt", b"zulu"];

struct Known {
    /// In lower case. Empty for the zone that the system is set to. A path is as it was asked for, and so is a POSIX rule
    /// of `TZ`, which has a `:` before it.
    name: Vec<u8>,
    id: u32,
    zone: Zone,
    /// The name as the files of `ICU_DATA` or `ICU_TIMEZONE_FILES_DIR` write it, if the zone is one of theirs.
    spelled: Option<String>,
    /// If the history is the one that the program carries.
    is_carried: bool,
}

static KNOWN: RwLock<Vec<&'static Known>> = RwLock::new(Vec::new());

pub(crate) fn read(path: &[u8]) -> Option<Zone> {
    Zone::parse(&File::read_from(Fd::cwd(), path).ok()?)
}

/// The zone with this name while `ICU_DATA` or `ICU_TIMEZONE_FILES_DIR` names files, and its name as the data write it,
/// which a spelling of UTC does not have. `None` if neither variable names files, `Some(None)` if the data have no such zone.
pub fn zone_of_files(name: &[u8]) -> Option<Option<(Option<&'static str>, &'static Zone)>> {
    crate::intl_format::reads_files().then(|| find(name).map(|known| (known.spelled.as_deref(), &known.zone)))
}

/// The zone file with this name, however its letters are written.
fn read_named(name: &[u8]) -> Option<Zone> {
    let first = strings::split(name, b"/").next()?;
    if !is_name(name)
        || NOT_ZONES
            .iter()
            .any(|other| first.eq_ignore_ascii_case(other))
    {
        return None;
    }
    let mut path = Path::from(FOLDER);
    path.push(name);
    if let Some(zone) = read(&path) {
        return Some(zone);
    }
    let mut path = Path::from(FOLDER);
    for part in strings::split(name, b"/") {
        let folder = bun_sys::Dir::open(&path).ok()?;
        let mut entries = bun_sys::iterate_dir(folder.fd());
        let spelled = loop {
            let entry = entries.next().ok()??;
            if entry.name.slice_u8().eq_ignore_ascii_case(part) {
                break entry.name.slice_u8().to_vec();
            }
        };
        path.push(&spelled);
    }
    read(&path)
}

fn known_in(zones: &[&'static Known], name: &[u8]) -> Option<&'static Known> {
    zones.iter().copied().find(|known| known.name == name)
}

/// `None` for a name that no zone has. An empty one stands for the zone that the system is set to, a path for the zone in
/// that file, and one with a `:` before it for the zone of that POSIX rule.
fn find(name: &[u8]) -> Option<&'static Known> {
    let is_path = name.starts_with(b"/");
    let rule = name.strip_prefix(b":");
    let name = if is_path || rule.is_some() {
        name.to_vec()
    } else {
        name.to_ascii_lowercase()
    };
    if let Some(known) = known_in(&KNOWN.read(), &name) {
        return Some(known);
    }
    let in_data: &[u8] = if rule.is_some() || UTC_NAMES.contains(&name.as_slice()) || !crate::intl_format::reads_files() {
        b""
    } else if name.is_empty() {
        name_of_system_zone()
    } else if is_path {
        name_in_path(&name).unwrap_or(b"")
    } else {
        &name
    };
    let from_data = (!in_data.is_empty()).then(|| crate::intl_format::rules_from_files(in_data)).flatten();
    let carried = if from_data.is_some() || rule.is_some() || UTC_NAMES.contains(&name.as_slice()) {
        None
    } else if name.is_empty() {
        name_of_system_link().and_then(|name| own_zones::carried(&name))
    } else if is_path {
        name_in_path(&name).and_then(own_zones::carried)
    } else {
        own_zones::carried(&name)
    };
    let is_carried = carried.is_some();
    let mut spelled = None;
    let zone = if let Some(found) = from_data {
        let (written, zone) = found?;
        spelled = Some(written);
        zone
    } else if let Some(zone) = carried {
        zone
    } else if name.is_empty() {
        read(SYSTEM_ZONE).unwrap_or(Zone::UTC)
    } else if is_path {
        read(&name)?
    } else if let Some(rule) = rule {
        Zone::of_rule(rule)?
    } else if UTC_NAMES.contains(&name.as_slice()) {
        Zone::UTC
    } else {
        read_named(&name).or_else(|| own_zones::zone_without_file(&name))?
    };
    let mut zones = KNOWN.write();
    if let Some(known) = known_in(&zones, &name) {
        return Some(known);
    }
    let id = u32::try_from(zones.len()).ok()?;
    let known: &'static Known = Box::leak(Box::new(Known {
        name,
        id,
        zone,
        spelled,
        is_carried,
    }));
    zones.push(known);
    Some(known)
}

/// `id` comes from one of the functions below.
fn zone(id: u32) -> &'static Zone {
    &KNOWN.read()[id as usize].zone
}

/// The zone of `TZ`, or without it the one that the system is set to. Where no zone file has the name, `TZ` is read as a
/// POSIX rule, and it is UTC if it is none.
fn of_process() -> Option<&'static Known> {
    let Some(name) = bun_core::getenv_z(bun_core::zstr!("TZ")) else {
        return find(b"").or_else(|| find(b"utc"));
    };
    let name = without_variant(name.strip_prefix(b":").unwrap_or(name));
    let known = if name.is_empty() {
        None
    } else if SPELLINGS_OF_UTC.contains(&name) {
        find(b"utc")
    } else {
        let rule = [b":", name].concat();
        let known_rule = known_in(&KNOWN.read(), &rule);
        known_rule
            .or_else(|| find(name))
            .or_else(|| find(&rule))
    };
    known.or_else(|| find(b"utc"))
}

/// If `TZ` asks for UTC by one of its names, which no file of the system then says otherwise.
fn is_spelling_of_utc(value: &[u8]) -> bool {
    let name = without_variant(value.strip_prefix(b":").unwrap_or(value));
    SPELLINGS_OF_UTC.contains(&name) || UTC_NAMES.iter().any(|utc| name.eq_ignore_ascii_case(utc))
}

/// `posix/` and `right/` name the same zone as what follows them, which the stock Bun takes them for.
pub fn without_variant(name: &[u8]) -> &[u8] {
    name.strip_prefix(b"posix/")
        .or_else(|| name.strip_prefix(b"right/"))
        .unwrap_or(name)
}

/// The part of the path of a zone file that is the name of the zone, `None` for a path that leads elsewhere.
pub fn name_in_path(path: &[u8]) -> Option<&[u8]> {
    const FOLDER_NAME: &[u8] = b"/zoneinfo/";
    strings::index_of(path, FOLDER_NAME).map(|at| without_variant(&path[at + FOLDER_NAME.len()..]))
}

/// The zone name in the target of the link `/etc/localtime`. `None` if it is a file of its own: its history is then whatever
/// was copied there, so the file is read and no carried zone takes its place. `None` too for a link that leads to no zone
/// file that can be read: the system is then at UTC, whatever the link is called.
fn name_of_system_link() -> Option<Vec<u8>> {
    read(SYSTEM_ZONE)?;
    let mut buffer = [0u8; 512];
    let length = bun_sys::readlink(bun_core::zstr!("/etc/localtime"), &mut buffer).ok()?;
    name_in_path(&buffer[..length]).map(<[u8]>::to_vec)
}

/// The name of the zone that the system is set to: the one in the target of the link `/etc/localtime`, or the one that a file
/// there has the history of since 1970. UTC without such a file, and empty if nothing says the name.
pub fn name_of_system_zone() -> &'static [u8] {
    static NAME: std::sync::OnceLock<Vec<u8>> = std::sync::OnceLock::new();
    NAME.get_or_init(|| {
        let Some(zone) = read(SYSTEM_ZONE) else {
            return b"UTC".to_vec();
        };
        name_of_system_link().unwrap_or_else(|| {
            own_zones::name_by_history(&zone).map_or_else(Vec::new, |name| name.as_bytes().to_vec())
        })
    })
}

/// The name of the zone, its offset from UTC and whether it has summer time, at `time` in seconds since 1970. The name
/// is in lower case if it was asked for, and empty if the zone has none.
pub(crate) fn at(id: u32, time: i64) -> (&'static [u8], i32, bool) {
    let known: &'static Known = KNOWN.read()[id as usize];
    let name = match known.name.as_slice() {
        _ if let Some(spelled) = &known.spelled => spelled.as_bytes(),
        b"" => name_of_system_zone(),
        rule if rule.starts_with(b":") && known.zone == Zone::UTC => b"utc",
        rule if rule.starts_with(b":") => b"",
        path if path.starts_with(b"/") => name_in_path(path).unwrap_or(b""),
        name => name,
    };
    (name, known.zone.offset_at(time), known.zone.is_summer_at(time))
}

pub(crate) fn resolve(name: &[u8]) -> Option<u32> {
    if name.is_empty() || name.starts_with(b"/") || name.starts_with(b":") {
        return None;
    }
    find(name).map(|known| known.id)
}

pub(crate) fn id_of_process() -> u32 {
    of_process().map_or(0, |known| known.id)
}

pub(crate) fn zone_of_process() -> Option<&'static Zone> {
    of_process().map(|known| &known.zone)
}

/// Whether the zone is out of the file of the system with this name, in an executable that was cut without the histories. The C
/// library wants the name as the file is written and counts in UTC for any other, and [`read_named`] takes it in any case of letters.
fn is_from_named_file(known: &Known) -> bool {
    !own_zones::has_zones() && is_name(&known.name) && !UTC_NAMES.contains(&known.name.as_slice())
}

pub(crate) fn carried_zone_of_process() -> Option<&'static Zone> {
    static UTC: Zone = Zone::UTC;
    if bun_core::getenv_z(bun_core::zstr!("TZ")).is_some_and(is_spelling_of_utc) {
        return Some(&UTC);
    }
    of_process()
        .filter(|known| known.is_carried || is_from_named_file(known))
        .map(|known| &known.zone)
}

pub(crate) fn offset_seconds(ms: i64, id: u32) -> i64 {
    i64::from(zone(id).offset_at(ms.div_euclid(1000)))
}

pub(crate) fn date_time_of_ms(ms: f64, id: u32) -> GregorianDateTime {
    let time = (ms as i64).clamp(-LAST, LAST).div_euclid(1000);
    let local = time + i64::from(zone(id).offset_at(time));
    let (days, rest) = (local.div_euclid(DAY), local.rem_euclid(DAY));
    let date = Date::of_day(days);
    GregorianDateTime {
        year: date.year as i32,
        month: date.month as i32,
        day: date.day as i32,
        hour: (rest / 3600) as i32,
        minute: (rest / 60 % 60) as i32,
        second: (rest % 60) as i32,
        weekday: weekday_of_day(days) as i32,
    }
}

/// `fields` are the year, the month from 1, the day, the hour, the minute and the second. NaN for a time that `Date` does
/// not know.
pub(crate) fn ms_of_date_time(fields: [i32; 6], millisecond: i32, id: u32) -> f64 {
    let [year, month, day, hour, minute, second] = fields.map(i64::from);
    let days = Date { year, month, day }.days();
    let local = days * DAY + hour * 3600 + minute * 60 + second;
    let ms = zone(id).time_of_local(local) * 1000 + i64::from(millisecond);
    if ms.abs() <= LAST {
        ms as f64
    } else {
        f64::NAN
    }
}

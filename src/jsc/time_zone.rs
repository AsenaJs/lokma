//! Time zones by name for SQL and `Bun.cron`, from the zone files of the system. JavaScriptCore has its own.
//!
//! A `TimeZoneID` counts the zones in the order in which they were asked for. The zones stay for as long as the process
//! runs. `Date` does not come here: it asks the C library, which goes by `TZ`. The zone of the process is the one that the
//! C library would take.

use core::ffi::c_int;

use bun_core::strings;
use bun_paths::Path;
use bun_sys::{Fd, File};
use bun_threading::RwLock;
use bun_time_zone::{Date, Zone, is_name, weekday_of_day};

use crate::JSGlobalObject;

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
/// These work without files too.
const UTC_NAMES: [&[u8]; 6] = [b"utc", b"z", b"gmt", b"etc/utc", b"etc/gmt", b"zulu"];

struct Known {
    /// In lower case. Empty for the zone that the system is set to.
    name: Vec<u8>,
    id: u32,
    zone: Zone,
}

static KNOWN: RwLock<Vec<&'static Known>> = RwLock::new(Vec::new());

fn read(path: &[u8]) -> Option<Zone> {
    Zone::parse(&File::read_from(Fd::cwd(), path).ok()?)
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

/// `None` for a name that no zone has. An empty one stands for the zone that the system is set to, a path for the zone in
/// that file.
fn find(name: &[u8]) -> Option<&'static Known> {
    let is_path = name.starts_with(b"/");
    let name = if is_path {
        name.to_vec()
    } else {
        name.to_ascii_lowercase()
    };
    let known = |zones: &[&'static Known]| zones.iter().copied().find(|known| known.name == name);
    if let Some(known) = known(&KNOWN.read()) {
        return Some(known);
    }
    let zone = if name.is_empty() {
        read(SYSTEM_ZONE).unwrap_or(Zone::UTC)
    } else if is_path {
        read(&name)?
    } else if UTC_NAMES.contains(&name.as_slice()) {
        Zone::UTC
    } else {
        read_named(&name)?
    };
    let mut zones = KNOWN.write();
    if let Some(known) = known(&zones) {
        return Some(known);
    }
    let id = u32::try_from(zones.len()).ok()?;
    let known: &'static Known = Box::leak(Box::new(Known { name, id, zone }));
    zones.push(known);
    Some(known)
}

/// `id` comes from one of the functions below.
fn zone(id: u32) -> &'static Zone {
    &KNOWN.read()[id as usize].zone
}

/// The zone of `TZ`, or without it the one that the system is set to. UTC for a `TZ` that names no zone.
fn of_process() -> Option<&'static Known> {
    let Some(name) = bun_core::getenv_z(bun_core::zstr!("TZ")) else {
        return find(b"");
    };
    let name = name.strip_prefix(b":").unwrap_or(name);
    let known = if name.is_empty() { None } else { find(name) };
    known.or_else(|| find(b"utc"))
}

/// `name` and `length` are those of a slice of Rust.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__resolveTimeZoneID(name: *const u8, length: usize) -> u32 {
    let name = unsafe { core::slice::from_raw_parts(name, length) };
    let known = if name.is_empty() || name.starts_with(b"/") {
        None
    } else {
        find(name)
    };
    known.map_or(u32::MAX, |known| known.id)
}

#[unsafe(no_mangle)]
extern "C" fn Bun__localTimeZoneID(_: &JSGlobalObject) -> u32 {
    Bun__processTimeZoneID()
}

#[unsafe(no_mangle)]
extern "C" fn Bun__processTimeZoneID() -> u32 {
    of_process().map_or(0, |known| known.id)
}

#[unsafe(no_mangle)]
extern "C" fn Bun__utcOffsetNanosecondsInZone(ms: i64, id: u32) -> i64 {
    i64::from(zone(id).offset_at(ms.div_euclid(1000))) * 1_000_000_000
}

#[unsafe(no_mangle)]
extern "C" fn Bun__msToGregorianDateTimeInZone(
    _: &JSGlobalObject,
    ms: f64,
    id: u32,
    year: &mut c_int,
    month: &mut c_int,
    day: &mut c_int,
    hour: &mut c_int,
    minute: &mut c_int,
    second: &mut c_int,
    weekday: &mut c_int,
) {
    let time = (ms as i64).clamp(-LAST, LAST).div_euclid(1000);
    let local = time + i64::from(zone(id).offset_at(time));
    let (days, rest) = (local.div_euclid(DAY), local.rem_euclid(DAY));
    let date = Date::of_day(days);
    *year = date.year as c_int;
    *month = date.month as c_int;
    *day = date.day as c_int;
    *hour = (rest / 3600) as c_int;
    *minute = (rest / 60 % 60) as c_int;
    *second = (rest % 60) as c_int;
    *weekday = weekday_of_day(days) as c_int;
}

#[unsafe(no_mangle)]
extern "C" fn Bun__gregorianDateTimeToMSInZone(
    _: &JSGlobalObject,
    year: c_int,
    month: c_int,
    day: c_int,
    hour: c_int,
    minute: c_int,
    second: c_int,
    millisecond: c_int,
    id: u32,
) -> f64 {
    let [year, month, day, hour, minute, second] =
        [year, month, day, hour, minute, second].map(i64::from);
    let days = Date { year, month, day }.days();
    let local = days * DAY + hour * 3600 + minute * 60 + second;
    let ms = zone(id).time_of_local(local) * 1000 + i64::from(millisecond);
    if ms.abs() <= LAST {
        ms as f64
    } else {
        f64::NAN
    }
}

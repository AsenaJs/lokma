//! The time zones that the program carries, `bun_intl::history`. They go first, as the data of ICU do in the stock Bun: what
//! the files of the system say about a zone that is here is not read, however new they are and whatever they were built with.
//! The files only answer for what is not here, a name that is newer than the program, a file that `TZ` gives as a path
//! outside of a `zoneinfo` folder, and an executable that was cut without the histories.
//!
//! `set_time_zone_from_env` in `src/runtime/cli/run_command.rs` sets the zone at the start. A compiled program goes by the `TZ` of
//! its environment and not by one in `.env`, as in the stock Bun.
//!
//! An executable whose runtime was cut for its program (`src/lokma/cut`) has them only if the program can ask for a local
//! time. One that asks all the same says so once on stderr.

use crate::time_zone;
use bun_core::strings;
use bun_time_zone::Zone;
use std::sync::atomic::{AtomicBool, Ordering};

static HAS_ZONES: AtomicBool = AtomicBool::new(false);

/// Says that the histories are there. A cut leaves this function out together with them, and what stands in its place does
/// nothing (`scripts/build/lokma/cut-rules.ts`). It writes to a variable of its own, so that no other function has its code.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_zones_use() {
    HAS_ZONES.store(true, Ordering::Relaxed);
}

pub(crate) fn has_zones() -> bool {
    lokma_zones_use();
    HAS_ZONES.load(Ordering::Relaxed)
}

/// Everything that reads the histories goes through here, once [`has_zones`] has said that they are there. A cut leaves this
/// function out by its name, and with it what only it refers to.
#[inline(never)]
fn with_zones<T>(f: impl FnOnce() -> T) -> T {
    f()
}

#[cold]
fn say_left_out(what: core::fmt::Arguments<'_>) {
    static IS_SAID: AtomicBool = AtomicBool::new(false);
    if !IS_SAID.swap(true, Ordering::Relaxed) {
        bun_core::output::File::stderr().write_fmt(format_args!(
            "lokma: the time zones were left out of this executable, because nothing in the program names Date, and {what}. To keep them, build with --keep=Date\n"
        ));
    }
}

/// The history of the zone with this name, in any case of letters. `None` for a name that is not here, and if the histories
/// were left out.
pub fn carried(name: &[u8]) -> Option<Zone> {
    let name = bun_intl::zone::canonical_name(name)?;
    has_zones().then(|| with_zones(|| bun_intl::history::zone_named(name.as_bytes())))?
}

/// The same after the system was found to have no file for the name either, which says so if the histories were left out.
pub fn zone_without_file(name: &[u8]) -> Option<Zone> {
    carried(name).or_else(|| {
        if !has_zones()
            && let Some(name) = bun_intl::zone::canonical_name(name)
        {
            say_left_out(format_args!("the system has no file for {name}"));
        }
        None
    })
}

/// The name of a zone whose file does not say it, from what its clocks have shown since 1970. Of the names for the same time
/// it is the one of the IANA database.
pub(crate) fn name_by_history(zone: &Zone) -> Option<&'static str> {
    if zone.is_utc() {
        return Some("UTC");
    }
    if !has_zones() {
        say_left_out(format_args!("the file of the system does not name its zone"));
        return None;
    }
    with_zones(|| bun_intl::history::name_of(zone))
}

/// The zone that a path in `TZ` names, if there is no such file. `None` for any other `TZ`.
pub fn name_of_missing_file(path: &[u8]) -> Option<&[u8]> {
    if !strings::has_prefix(path, b"/") || time_zone::read(path).is_some() {
        return None;
    }
    let name = time_zone::name_in_path(path)?;
    bun_intl::zone::canonical_name(name).map(|_| name)
}

/// Whether the file at the path can be read as a zone. One that is cut off cannot, and the C library counts in UTC with it.
///
/// # Safety
/// `path` has `length` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__isTimeZoneFile(path: *const u8, length: usize) -> bool {
    let path = unsafe { core::slice::from_raw_parts(path, length) };
    time_zone::read(path).is_some()
}

/// Whether there is a zone with this name, whatever files the system has: also one that only the data of `ICU_DATA` or
/// `ICU_TIMEZONE_FILES_DIR` know.
///
/// # Safety
/// `name` has `length` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__isTimeZoneName(name: *const u8, length: usize) -> bool {
    let name = unsafe { core::slice::from_raw_parts(name, length) };
    bun_intl::zone::canonical_name(name).is_some() || matches!(time_zone::zone_of_files(name), Some(Some(_)))
}

/// Whether the data of `ICU_DATA` or `ICU_TIMEZONE_FILES_DIR` replace those of the system and have no such zone.
///
/// # Safety
/// `name` has `length` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__zoneFilesLack(name: *const u8, length: usize) -> bool {
    let name = unsafe { core::slice::from_raw_parts(name, length) };
    matches!(time_zone::zone_of_files(name), Some(None))
}

/// The zone of the process if the program carries it, which `Date` then goes by. NULL leaves `Date` to the C library. It
/// stays for as long as the process runs.
#[unsafe(no_mangle)]
extern "C" fn Bun__ownTimeZoneOfProcess() -> Option<&'static Zone> {
    time_zone::carried_zone_of_process()
}

/// Seconds east of UTC at `time`, in seconds since 1970.
#[unsafe(no_mangle)]
extern "C" fn Bun__offsetInOwnTimeZone(zone: &Zone, time: i64) -> i32 {
    zone.offset_at(time)
}

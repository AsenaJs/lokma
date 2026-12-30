//! The time zones of the library. Names and which of them mean the same are compiled into the library, the history of a
//! zone comes from `bun_jsc::own_zones` when it is first asked for, and from `/usr/share/zoneinfo` for one that the program
//! does not carry. With `ICU_DATA` or `ICU_TIMEZONE_FILES_DIR` set, the history of a zone is the one of those files.

use std::borrow::Cow;

use bun_paths::Path;
use bun_sys::{Fd, File};
use bun_threading::RwLock;
use bun_time_zone::Zone;
use timezone_provider::CompiledNormalizer;
use timezone_provider::TimeZoneProviderError;
use timezone_provider::epoch_nanoseconds::EpochNanoseconds;
use timezone_provider::provider::{
    CandidateEpochNanoseconds, EpochNanosecondsAndOffset, GapEntryOffsets, IsoDateTime,
    NormalizedId, ResolvedId, TimeZoneId, TimeZoneNormalizer, TimeZoneProvider,
    TransitionDirection, UtcOffsetSeconds,
};

const FOLDER: &[u8] = b"/usr/share/zoneinfo";
const SECOND: i128 = 1_000_000_000;

type Result<T> = core::result::Result<T, TimeZoneProviderError>;

struct Loaded {
    name: NormalizedId,
    zone: Zone,
    /// For a name that the library does not have, which only data of `ICU_DATA` or `ICU_TIMEZONE_FILES_DIR` can.
    of_files: Option<&'static str>,
}

/// The names that only files have are numbered from here, by the place of their zone in `LOADED`.
const OF_FILES: usize = usize::MAX / 2;

static LOADED: RwLock<Vec<&'static Loaded>> = RwLock::new(Vec::new());

const UNKNOWN: TimeZoneProviderError = TimeZoneProviderError::Range("Unknown time zone identifier");

fn read(name: &str) -> Option<Zone> {
    let mut path = Path::from(FOLDER);
    path.push(name.as_bytes());
    Zone::parse(&File::read_from(Fd::cwd(), &path).ok()?)
}

fn load(name: NormalizedId) -> Result<ResolvedId> {
    let find = |loaded: &[&Loaded]| loaded.iter().position(|loaded| loaded.name == name);
    if let Some(index) = find(&LOADED.read()) {
        return Ok(ResolvedId(index));
    }
    let text = CompiledNormalizer.identifier(name)?;
    let zone = match bun_jsc::zone_of_files(text.as_bytes()) {
        Some(found) => found.ok_or(UNKNOWN)?.1.clone(),
        None => match bun_jsc::own_zones::carried(text.as_bytes()).or_else(|| read(text)) {
            Some(zone) => zone,
            None if matches!(text, "UTC" | "GMT" | "Etc/UTC" | "Etc/GMT") => Zone::UTC,
            None => bun_jsc::own_zones::zone_without_file(text.as_bytes()).ok_or(UNKNOWN)?,
        },
    };
    let mut loaded = LOADED.write();
    if let Some(index) = find(&loaded) {
        return Ok(ResolvedId(index));
    }
    loaded.push(Box::leak(Box::new(Loaded { name, zone, of_files: None })));
    Ok(ResolvedId(loaded.len() - 1))
}

fn load_of_files(identifier: &[u8]) -> Option<TimeZoneId> {
    let (written, zone) = bun_jsc::zone_of_files(identifier)??;
    let written = written?;
    let mut loaded = LOADED.write();
    let index = loaded.iter().position(|loaded| loaded.of_files == Some(written)).unwrap_or_else(|| {
        let name = NormalizedId(OF_FILES + loaded.len());
        loaded.push(Box::leak(Box::new(Loaded { name, zone: zone.clone(), of_files: Some(written) })));
        loaded.len() - 1
    });
    Some(TimeZoneId { normalized: NormalizedId(OF_FILES + index), resolved: ResolvedId(index) })
}

fn zone(id: TimeZoneId) -> Result<&'static Zone> {
    LOADED
        .read()
        .get(id.resolved.0)
        .map(|loaded| &loaded.zone)
        .ok_or(UNKNOWN)
}

fn id_of(name: NormalizedId) -> Result<TimeZoneId> {
    Ok(TimeZoneId { normalized: name, resolved: load(name)? })
}

fn seconds_of(nanoseconds: i128) -> i64 {
    nanoseconds.div_euclid(SECOND) as i64
}

#[derive(Clone, Copy)]
pub(crate) struct Zones;

impl TimeZoneProvider for Zones {
    fn get(&self, identifier: &[u8]) -> Result<TimeZoneId> {
        if identifier.eq_ignore_ascii_case(b"factory") {
            return Err(UNKNOWN);
        }
        match CompiledNormalizer.normalized(identifier) {
            Ok(name) => id_of(name),
            Err(unknown) => load_of_files(identifier).ok_or(unknown),
        }
    }

    fn identifier(&self, id: TimeZoneId) -> Result<Cow<'_, str>> {
        if let Some(index) = id.normalized.0.checked_sub(OF_FILES) {
            let written = LOADED.read().get(index).and_then(|loaded| loaded.of_files);
            return written.map(Cow::Borrowed).ok_or(UNKNOWN);
        }
        Ok(Cow::Borrowed(CompiledNormalizer.identifier(id.normalized)?))
    }

    fn canonicalized(&self, id: TimeZoneId) -> Result<TimeZoneId> {
        if id.normalized.0 >= OF_FILES {
            return Ok(id);
        }
        id_of(CompiledNormalizer.canonicalized(id.normalized)?)
    }

    fn candidate_nanoseconds_for_local_epoch_nanoseconds(
        &self,
        id: TimeZoneId,
        local: IsoDateTime,
    ) -> Result<CandidateEpochNanoseconds> {
        let zone = zone(id)?;
        let nanoseconds = local.as_nanoseconds().0;
        let seconds = seconds_of(nanoseconds);
        let at = |offset: i32| EpochNanosecondsAndOffset {
            ns: EpochNanoseconds(nanoseconds - i128::from(offset) * SECOND),
            offset: UtcOffsetSeconds(i64::from(offset)),
        };
        Ok(match zone.offsets_of_local(seconds) {
            [Some(first), Some(second)] => CandidateEpochNanoseconds::Two([at(first), at(second)]),
            [Some(only), None] | [None, Some(only)] => CandidateEpochNanoseconds::One(at(only)),
            [None, None] => {
                let (change, before, after) = zone
                    .gap_of_local(seconds)
                    .ok_or(TimeZoneProviderError::Assert("a gap without a change"))?;
                CandidateEpochNanoseconds::Zero(GapEntryOffsets {
                    offset_before: UtcOffsetSeconds(i64::from(before)),
                    offset_after: UtcOffsetSeconds(i64::from(after)),
                    transition_epoch: EpochNanoseconds(i128::from(change) * SECOND),
                })
            }
        })
    }

    fn transition_nanoseconds_for_utc_epoch_nanoseconds(
        &self,
        id: TimeZoneId,
        epoch_nanoseconds: i128,
    ) -> Result<UtcOffsetSeconds> {
        let offset = zone(id)?.offset_at(seconds_of(epoch_nanoseconds));
        Ok(UtcOffsetSeconds(i64::from(offset)))
    }

    fn get_time_zone_transition(
        &self,
        id: TimeZoneId,
        epoch_nanoseconds: i128,
        direction: TransitionDirection,
    ) -> Result<Option<EpochNanoseconds>> {
        let zone = zone(id)?;
        let seconds = seconds_of(epoch_nanoseconds);
        let change = match direction {
            TransitionDirection::Next => zone.change_after(seconds),
            TransitionDirection::Previous => {
                let is_between = epoch_nanoseconds.rem_euclid(SECOND) != 0;
                zone.change_before(seconds + i64::from(is_between))
            }
        };
        Ok(change.map(|change| EpochNanoseconds(i128::from(change) * SECOND)))
    }
}

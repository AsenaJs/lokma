//! The time zones of the library on the zone files of the system. Names and which of them mean the same are compiled
//! into the library, the history of a zone is read from `/usr/share/zoneinfo` when it is first asked for.

use std::borrow::Cow;
use std::cell::Cell;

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
}

static LOADED: RwLock<Vec<&'static Loaded>> = RwLock::new(Vec::new());

thread_local! {
    static WAS_SKIPPED: Cell<bool> = const { Cell::new(false) };
}

/// Whether the local time that this thread asked about last is one that its zone skips. The library has one error
/// for that and for a time that occurs twice.
pub(crate) fn was_last_local_time_skipped() -> bool {
    WAS_SKIPPED.get()
}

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
    let zone = match read(text) {
        Some(zone) => zone,
        None if matches!(text, "UTC" | "GMT" | "Etc/UTC" | "Etc/GMT") => Zone::UTC,
        None => return Err(UNKNOWN),
    };
    let mut loaded = LOADED.write();
    if let Some(index) = find(&loaded) {
        return Ok(ResolvedId(index));
    }
    loaded.push(Box::leak(Box::new(Loaded { name, zone })));
    Ok(ResolvedId(loaded.len() - 1))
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
        id_of(CompiledNormalizer.normalized(identifier)?)
    }

    fn identifier(&self, id: TimeZoneId) -> Result<Cow<'_, str>> {
        Ok(Cow::Borrowed(CompiledNormalizer.identifier(id.normalized)?))
    }

    fn canonicalized(&self, id: TimeZoneId) -> Result<TimeZoneId> {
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
        let offsets = zone.offsets_of_local(seconds);
        WAS_SKIPPED.set(offsets == [None, None]);
        Ok(match offsets {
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

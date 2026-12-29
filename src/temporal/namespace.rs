//! `Temporal.Now`.

use std::time::{SystemTime, UNIX_EPOCH};

use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_jsc::{JSGlobalObject, JSValue, JsClass, JsResult};
use temporal_rs::{Calendar, Instant, TimeZone, ZonedDateTime};
use timezone_provider::CompiledNormalizer;
use timezone_provider::provider::TimeZoneNormalizer;

use crate::convert::{self, lib, lossy, range_error};
use crate::provider::Zones;

unsafe extern "C" {
    safe fn Bun__FakeTimers__overriddenDateNow(global: &JSGlobalObject) -> f64;
}

/// What the path of a zone file says after `zoneinfo/`.
fn name_in(path: &[u8]) -> Option<&[u8]> {
    let folder: &[u8] = b"zoneinfo/";
    let at = bun_core::strings::index_of(path, folder)?;
    Some(&path[at + folder.len()..])
}

/// The zone of `TZ`, or without it the one that the system is set to. UTC if that is no zone.
pub(crate) fn system_time_zone_name() -> String {
    let name = match bun_core::getenv_z(bun_core::zstr!("TZ")) {
        Some(value) => {
            let value = value.strip_prefix(b":").unwrap_or(value);
            if value.starts_with(b"/") { name_in(value).map(<[u8]>::to_vec) } else { Some(value.to_vec()) }
        }
        None => Some(bun_jsc::name_of_system_zone().to_vec()),
    };
    let known = |name: Vec<u8>| {
        if name.is_empty() {
            return None;
        }
        let of_files = bun_jsc::zone_of_files(&name);
        if matches!(of_files, Some(None)) {
            return None;
        }
        let Ok(found) = CompiledNormalizer.normalized(&name) else {
            return of_files.flatten().and_then(|(written, _)| written).map(str::to_owned);
        };
        let primary = CompiledNormalizer.canonicalized(found).ok()?;
        let primary = CompiledNormalizer.identifier(primary).ok()?;
        if matches!(primary, "UTC" | "GMT" | "Etc/UTC" | "Etc/GMT") {
            return Some("UTC".to_owned());
        }
        Some(CompiledNormalizer.identifier(found).ok()?.to_owned())
    };
    name.and_then(known).unwrap_or_else(|| "UTC".to_owned())
}

pub(crate) fn system_time_zone(g: &JSGlobalObject) -> JsResult<TimeZone> {
    let name = system_time_zone_name();
    lib(g, TimeZone::try_from_identifier_str_with_provider(&name, &Zones))
}

fn now(g: &JSGlobalObject) -> JsResult<Instant> {
    let mocked = Bun__FakeTimers__overriddenDateNow(g);
    if mocked.is_nan() {
        let since = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map_or(0, |since| since.as_nanos() as i128);
        return lib(g, Instant::try_new(since));
    }
    match Instant::try_new((mocked as i128).saturating_mul(1_000_000)) {
        Ok(instant) => Ok(instant),
        Err(_) => {
            let shown = convert::text(g, JSValue::js_number(mocked))?;
            Err(range_error(
                g,
                format_args!(
                    "Overridden current time {} ms is outside of supported range for Temporal.Now",
                    lossy(&shown)
                ),
            ))
        }
    }
}

/// The time now in the zone that `time_zone` names, or in the one of the system.
fn zoned(g: &JSGlobalObject, time_zone: JSValue) -> JsResult<ZonedDateTime> {
    let time_zone = if time_zone.is_undefined() {
        system_time_zone(g)?
    } else {
        convert::time_zone(g, time_zone)?
    };
    let instant = now(g)?;
    lib(
        g,
        ZonedDateTime::try_new_with_provider(
            instant.as_i128(),
            time_zone,
            Calendar::default(),
            &Zones,
        ),
    )
}

pub(crate) fn now_instant<'a>(cx: &mut JsScope<'a>) -> JsResult<JSValue> {
    let g = cx.global();
    Ok(crate::instant::Instant::new(now(g)?).to_js(g))
}

pub(crate) fn now_time_zone_id<'a>(cx: &mut JsScope<'a>) -> JsResult<JSValue> {
    convert::string(cx.global(), &system_time_zone_name())
}

pub(crate) fn now_plain_date_iso<'a>(
    cx: &mut JsScope<'a>,
    time_zone: JsLocal<'a>,
) -> JsResult<JSValue> {
    let g = cx.global();
    let date = zoned(g, time_zone.to_js())?.to_plain_date();
    Ok(crate::plain_date::PlainDate(date).to_js(g))
}

pub(crate) fn now_plain_date_time_iso<'a>(
    cx: &mut JsScope<'a>,
    time_zone: JsLocal<'a>,
) -> JsResult<JSValue> {
    let g = cx.global();
    let date_time = zoned(g, time_zone.to_js())?.to_plain_date_time();
    Ok(crate::plain_date_time::PlainDateTime(date_time).to_js(g))
}

pub(crate) fn now_zoned_date_time_iso<'a>(
    cx: &mut JsScope<'a>,
    time_zone: JsLocal<'a>,
) -> JsResult<JSValue> {
    let g = cx.global();
    let zoned = zoned(g, time_zone.to_js())?;
    Ok(crate::zoned_date_time::ZonedDateTime::new(zoned).to_js(g))
}

pub(crate) fn now_plain_time_iso<'a>(
    cx: &mut JsScope<'a>,
    time_zone: JsLocal<'a>,
) -> JsResult<JSValue> {
    let g = cx.global();
    let time = zoned(g, time_zone.to_js())?.to_plain_time();
    Ok(crate::plain_time::PlainTime(time).to_js(g))
}

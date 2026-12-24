//! `Intl.DisplayNames` of the languages that `bun_intl` has no words for.

use super::locale;
use super::recent::Recent;
use super::{Failed, run};
use crate::common::locdspnm::LocaleDisplayNames;
use crate::common::locid::Locale;
use crate::common::memory::{try_collect, try_to_vec};
use crate::common::ucurr::{CurrencyName, ucurr_get_name};
use crate::common::uloc_keytype::ulocimp_to_legacy_type;
use crate::common::utypes::{U_UNSUPPORTED_ERROR, UErrorCode};
use crate::i18n::dtptngen::DateTimePatternGenerator;
use std::cell::RefCell;

/// The values of the option `type`.
pub const LANGUAGE: u8 = 0;
pub const REGION: u8 = 1;
pub const SCRIPT: u8 = 2;
pub const CURRENCY: u8 = 3;
pub const CALENDAR: u8 = 4;
pub const DATE_TIME_FIELD: u8 = 5;

/// The fields of `dateTimeField` as `UDateTimePatternField` numbers them.
const FIELDS: [(&[u8], usize); 12] = [
    (b"era", 0),
    (b"year", 1),
    (b"quarter", 2),
    (b"month", 3),
    (b"weekOfYear", 4),
    (b"weekday", 6),
    (b"day", 9),
    (b"dayPeriod", 10),
    (b"hour", 11),
    (b"minute", 12),
    (b"second", 13),
    (b"timeZoneName", 15),
];

thread_local! {
    static NAMES: RefCell<Recent<(u32, bool, bool), LocaleDisplayNames>> = const { RefCell::new(Recent::new()) };
}

/// The name of `code`, or `None` if the data have none. `width` is `long`, `short` or `narrow` as 0 to 2.
#[inline(never)]
pub fn name(id: u32, kind: u8, width: u8, is_dialect: bool, code: &[u8]) -> Result<Option<Vec<u16>>, Failed> {
    bun_removable_features::removable_definition!(IntlDisplayNames, name);
    run(|| {
        let entry = locale::entry(id).ok_or(U_UNSUPPORTED_ERROR)?;
        let found = match kind {
            CURRENCY => {
                let units = try_collect(code.iter().map(|&byte| u16::from(byte)))?;
                let style = match width {
                    0 => 1,
                    1 => 0,
                    _ => 2,
                };
                match ucurr_get_name(&units, entry.icu, style)? {
                    CurrencyName::Name(name) => Some(try_collect(name.units().iter())?),
                    CurrencyName::IsoCode(_) => None,
                }
            }
            DATE_TIME_FIELD => {
                let field = FIELDS.iter().find(|(name, _)| *name == code).map(|&(_, field)| field);
                let generator = DateTimePatternGenerator::create_instance(&Locale::new(Some(entry.icu)))?;
                let name = generator.field_display_name(field.ok_or(U_UNSUPPORTED_ERROR)?, width.into());
                name.map(try_to_vec).transpose()?
            }
            _ => {
                let key = (id, width != 0, is_dialect);
                let names = NAMES.with_borrow_mut(|known| match known.get(&key) {
                    Some(names) => Ok::<_, UErrorCode>(names),
                    None => known.add(key, LocaleDisplayNames::new(entry.icu, is_dialect, width != 0)?),
                })?;
                match kind {
                    LANGUAGE => names.locale_display_name(code),
                    REGION => names.region_display_name(code),
                    SCRIPT => names.script_display_name(code),
                    _ => {
                        let legacy = ulocimp_to_legacy_type(b"calendar", code);
                        names.calendar_display_name(legacy.map_or(code, |name| name.to_bytes()))
                    }
                }
                .ok()
            }
        };
        Ok(found)
    })
}

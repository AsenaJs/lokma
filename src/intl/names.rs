//! The names of languages, regions, scripts, currencies, calendars and date fields, and the words that
//! `src/js/internal/intl.ts` writes.

use crate::tables;

/// The name under `type;code`, or `style/type;code`. A key without `;` is one of the words.
pub fn display_name(key: &[u8]) -> Option<&'static str> {
    if std::str::from_utf8(key).ok()?.contains(';') {
        tables::ENGLISH.names.value(key)
    } else {
        tables::ENGLISH.words.value(key)
    }
}

//! The names of languages, regions, scripts, currencies, calendars and date fields, and the words that
//! `src/js/internal/intl.ts` writes.

use crate::tables;

/// The name under `type;code`, or `style/type;code`. A key without `;` is one of the words of the language.
pub fn display_name(language: u8, key: &[u8]) -> Option<&'static str> {
    let language = tables::language(language);
    if std::str::from_utf8(key).ok()?.contains(';') {
        language.names.value(key)
    } else {
        language.words.value(key)
    }
}

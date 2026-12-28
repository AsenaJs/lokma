//! The order of texts as ICU's collator has it with CLDR's root collation. `bun_core` compares with `Bun__collateUTF8` and
//! `Bun__collateUTF16` (`string/immutable/icu_collation.rs` there), `String.prototype.localeCompare` with
//! `Bun__collatorCompareUTF8` and `Bun__collatorCompareUTF16` (`src/quickjs/glue/collation.c`). Like `bun_exports`, they go
//! past `capi`.

use crate::common::memory::catch_oom_at_entry;
use crate::common::utypes::UErrorCode;
use crate::i18n::rulebasedcollator::{RuleBasedCollator, Unit};
use crate::i18n::ucol_res;
use crate::i18n::unicode::ucol::*;
use std::slice;
use std::sync::{Arc, OnceLock};

/// The bits of `settings`, which `collation.c` has too. Without any, the collator is the one of `en-US`.
const PRIMARY: u32 = 1;
const SECONDARY: u32 = 2;
const CASE_LEVEL: u32 = 4;
const NUMERIC: u32 = 8;
const UPPER_FIRST: u32 = 0x10;
const LOWER_FIRST: u32 = 0x20;
const IGNORES_PUNCTUATION: u32 = 0x40;
const SEARCH: u32 = 0x100;
/// From this bit on it is the number of a locale (`lokma/locale.rs`), or 0 for the root collation.
#[cfg(bun_engine_quickjs)]
const LOCALE: u32 = 9;

static COLLATORS: [OnceLock<RuleBasedCollator>; 2 * SEARCH as usize] =
    [const { OnceLock::new() }; 2 * SEARCH as usize];

fn open(settings: u32) -> Result<RuleBasedCollator, UErrorCode> {
    let tailoring = if settings & SEARCH == 0 {
        ucol_res::root()?
    } else {
        ucol_res::root_search()?
    };
    let mut collator = RuleBasedCollator::new(Arc::clone(tailoring));
    set_attributes(&mut collator, settings)?;
    Ok(collator)
}

fn set_attributes(collator: &mut RuleBasedCollator, settings: u32) -> Result<(), UErrorCode> {
    collator.set_attribute(UCOL_NORMALIZATION_MODE, UCOL_ON)?;
    for (bit, attribute, value) in [
        (PRIMARY, UCOL_STRENGTH, UCOL_PRIMARY),
        (SECONDARY, UCOL_STRENGTH, UCOL_SECONDARY),
        (CASE_LEVEL, UCOL_CASE_LEVEL, UCOL_ON),
        (NUMERIC, UCOL_NUMERIC_COLLATION, UCOL_ON),
        (UPPER_FIRST, UCOL_CASE_FIRST, UCOL_UPPER_FIRST),
        (LOWER_FIRST, UCOL_CASE_FIRST, UCOL_LOWER_FIRST),
        (IGNORES_PUNCTUATION, UCOL_ALTERNATE_HANDLING, UCOL_SHIFTED),
    ] {
        if settings & bit != 0 {
            collator.set_attribute(attribute, value)?;
        }
    }
    Ok(())
}

/// The collator of `settings`, which is made at its first use and never freed. The tables are compiled in, so only refused
/// memory can keep it from being made, and then the next call asks again.
fn collator(settings: u32) -> Option<&'static RuleBasedCollator> {
    #[cfg(bun_engine_quickjs)]
    if settings >> LOCALE != 0 {
        return of_data(settings);
    }
    #[cfg(bun_engine_quickjs)]
    if settings & SEARCH == 0
        && crate::has_icu()
        && crate::lokma::reads_files()
        && let Some(collator) = of_data(settings)
    {
        return Some(collator);
    }
    let cell = COLLATORS.get(settings as usize % COLLATORS.len())?;
    if let Some(collator) = cell.get() {
        return Some(collator);
    }
    let (Ok(collator), false) = catch_oom_at_entry(|| open(settings)) else {
        return None;
    };
    Some(cell.get_or_init(|| collator))
}

/// The collator of a locale as the data have it, or without a locale that of `en-US`, which files can replace.
#[cfg(bun_engine_quickjs)]
fn of_data(settings: u32) -> Option<&'static RuleBasedCollator> {
    bun_removable_features::removable_body_behind_value!(IntlLanguages, {
        crate::lokma::collation::collator(settings, LOCALE, |collator| {
            if settings >> LOCALE != 0 {
                collator.set_attribute(UCOL_CASE_FIRST, UCOL_OFF)?;
                collator.set_attribute(UCOL_ALTERNATE_HANDLING, UCOL_NON_IGNORABLE)?;
                collator.set_attribute(UCOL_STRENGTH, UCOL_TERTIARY)?;
                collator.set_attribute(UCOL_CASE_LEVEL, UCOL_OFF)?;
                collator.set_attribute(UCOL_NUMERIC_COLLATION, UCOL_OFF)?;
            }
            set_attributes(collator, settings)
        })
    })
}

/// Less than, equal to or greater than 0. After a failure the code units decide, so that only identical texts are equal.
fn compare<U: Unit + Ord>(settings: u32, a: &[U], b: &[U]) -> i32 {
    let Some(collator) = collator(settings) else {
        return a.cmp(b) as i32;
    };
    match catch_oom_at_entry(|| collator.compare(a, b)) {
        (Ok(order), false) => order,
        _ => a.cmp(b) as i32,
    }
}

/// # Safety
/// `text` has `length` units, or `length` is 0.
unsafe fn units<'a, U>(text: *const U, length: usize) -> &'a [U] {
    if length == 0 {
        &[]
    } else {
        unsafe { slice::from_raw_parts(text, length) }
    }
}

/// `a` and `b` are UTF-8. `is_numeric_and_base`: without regard to case and accents, and a run of digits counts as the
/// number that it is.
///
/// # Safety
/// `a` has `a_length` bytes and `b` has `b_length`, or the length is 0.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__collateUTF8(
    is_numeric_and_base: bool,
    a: *const u8,
    a_length: usize,
    b: *const u8,
    b_length: usize,
) -> i32 {
    let settings = if is_numeric_and_base {
        PRIMARY | NUMERIC
    } else {
        0
    };
    unsafe { compare(settings, units(a, a_length), units(b, b_length)) }
}

/// The same for UTF-16, in which half of a surrogate pair is what JavaScript compares.
///
/// # Safety
/// `a` has `a_length` units and `b` has `b_length`, or the length is 0.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__collateUTF16(
    is_numeric_and_base: bool,
    a: *const u16,
    a_length: usize,
    b: *const u16,
    b_length: usize,
) -> i32 {
    let settings = if is_numeric_and_base {
        PRIMARY | NUMERIC
    } else {
        0
    };
    unsafe { compare(settings, units(a, a_length), units(b, b_length)) }
}

/// `a` and `b` are UTF-8. `settings` are the bits above.
///
/// # Safety
/// `a` has `a_length` bytes and `b` has `b_length`, or the length is 0.
#[inline(never)]
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__collatorCompareUTF8(
    settings: u32,
    a: *const u8,
    a_length: usize,
    b: *const u8,
    b_length: usize,
) -> i32 {
    bun_removable_features::removable_definition!(IntlCollation, Bun__collatorCompareUTF8);
    unsafe { compare(settings, units(a, a_length), units(b, b_length)) }
}

/// The same for UTF-16.
///
/// # Safety
/// `a` has `a_length` units and `b` has `b_length`, or the length is 0.
#[inline(never)]
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__collatorCompareUTF16(
    settings: u32,
    a: *const u16,
    a_length: usize,
    b: *const u16,
    b_length: usize,
) -> i32 {
    bun_removable_features::removable_definition!(IntlCollation, Bun__collatorCompareUTF16);
    unsafe { compare(settings, units(a, a_length), units(b, b_length)) }
}

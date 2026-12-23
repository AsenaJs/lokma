//! The functions that `bun_core` calls: `string/immutable/icu_idna.rs` and `icu_properties.rs` there. They go past `capi`, so
//! that a program without JavaScriptCore has no symbol of ICU's C API.

use crate::common::memory::{catch_oom_at_entry, try_box, try_zeroed};
use crate::common::normalizer2::{Normalizer2, get_uts46_instance};
use crate::common::sink::{TextBuf as _, WritableAlias};
use crate::common::ucase::{CaseLocale, Mapping};
use crate::common::ubidi_props::ubidi_get_class;
use crate::common::unicode::uchar::{U_ARABIC_NUMBER, U_RIGHT_TO_LEFT, U_RIGHT_TO_LEFT_ARABIC};
use crate::common::ustrcase;
use crate::common::uts46::{OutputForm, Uts46};
use crate::common::utypes::{U_BUFFER_OVERFLOW_ERROR, U_MEMORY_ALLOCATION_ERROR, UErrorCode};
use std::ffi::c_void;
use std::ptr::{copy_nonoverlapping, null};
use std::slice;

const CHECK_BIDI: u32 = 4;
const CHECK_CONTEXTJ: u32 = 8;
const NONTRANSITIONAL_TO_ASCII: u32 = 0x10;
const NONTRANSITIONAL_TO_UNICODE: u32 = 0x20;
const TO_ASCII: u32 = CHECK_BIDI | CHECK_CONTEXTJ | NONTRANSITIONAL_TO_ASCII;

/// Runs the work of an exported function. A refused allocation is an error, whatever the work made of it.
fn run<T>(f: impl FnOnce() -> Result<T, UErrorCode>) -> Result<T, UErrorCode> {
    match catch_oom_at_entry(f) {
        (_, true) => Err(U_MEMORY_ALLOCATION_ERROR),
        (result, false) => result,
    }
}

/// `options` are `TO_ASCII` or `NONTRANSITIONAL_TO_UNICODE`. Null for others, and if memory is refused. What it returns is
/// never freed.
#[unsafe(no_mangle)]
extern "C" fn Bun__UIDNA__open(options: u32) -> *const c_void {
    let form = match options {
        TO_ASCII => OutputForm::Ascii,
        NONTRANSITIONAL_TO_UNICODE => OutputForm::Unicode,
        _ => return null(),
    };
    run(|| try_box(Uts46::new(form)?)).map_or(null(), |idna| Box::into_raw(idna).cast())
}

/// Returns the length of the result, which is written to `out` if it fits in `capacity`. If not, `status` says so.
///
/// # Safety
/// `idna` is from `Bun__UIDNA__open` with the options for the direction that `to_ascii` states. `name` has `length` units, and
/// `out` has room for `capacity` units.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__UIDNA__convert(
    idna: *const c_void,
    to_ascii: bool,
    name: *const u16,
    length: i32,
    out: *mut u16,
    capacity: i32,
    errors: &mut u32,
    status: &mut i32,
) -> i32 {
    let (idna, name) = unsafe {
        (
            &*idna.cast::<Uts46>(),
            slice::from_raw_parts(name, length as usize),
        )
    };
    debug_assert!(to_ascii == (idna.form == OutputForm::Ascii));
    let converted = run(|| {
        let mut buffer = try_zeroed(name.len())?;
        let mut text = WritableAlias::new(&mut buffer, name.len());
        let info = idna.convert(name, &mut text)?;
        let length = text.len();
        let fits = length <= capacity as usize;
        if fits {
            unsafe { copy_nonoverlapping(text.as_slice().as_ptr(), out, length) };
        }
        Ok((info.errors, length, fits))
    });
    let (found, length, failure) = match converted {
        Ok((found, length, true)) => (found, length, None),
        Ok((found, length, false)) => (found, length, Some(U_BUFFER_OVERFLOW_ERROR)),
        Err(failure) => (0, 0, Some(failure)),
    };
    *errors = found;
    *status = failure.map_or(0, |failure| failure.0);
    length as i32
}

/// Null on failure.
#[unsafe(no_mangle)]
extern "C" fn Bun__UNormalizer2__uts46() -> *const c_void {
    run(get_uts46_instance).map_or(null(), |normalizer| (&raw const *normalizer).cast())
}

/// Negative on failure.
///
/// # Safety
/// `normalizer` is from `Bun__UNormalizer2__uts46`, and `text` has `length` units.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__UNormalizer2__isNormalized(
    normalizer: *const c_void,
    text: *const u16,
    length: i32,
) -> i8 {
    let (normalizer, text) = unsafe {
        (
            &*normalizer.cast::<Normalizer2>(),
            slice::from_raw_parts(text, length as usize),
        )
    };
    run(|| normalizer.is_normalized(text)).map_or(-1, i8::from)
}

/// `toLocaleUpperCase` and `toLocaleLowerCase` where the language has its own rules: 1 is Turkish and Azerbaijani, 2
/// Lithuanian, 3 Greek. Returns the length of the result, which is written to `out` if it fits in `capacity`. Returns a
/// negative number if memory is refused.
///
/// # Safety
/// `text` has `length` units, and `out` has room for `capacity` units.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__mapCaseUTF16(
    language: u32,
    to_upper: bool,
    text: *const u16,
    length: i32,
    out: *mut u16,
    capacity: i32,
) -> i32 {
    let (text, out) = unsafe {
        (
            slice::from_raw_parts(text, length as usize),
            slice::from_raw_parts_mut(out, capacity as usize),
        )
    };
    let locale = match language {
        1 => CaseLocale::Turkish,
        2 => CaseLocale::Lithuanian,
        3 => CaseLocale::Greek,
        _ => CaseLocale::Root,
    };
    let mapping = if to_upper {
        Mapping::upper(locale)
    } else {
        Mapping::lower(locale)
    };
    run(|| Ok(ustrcase::map(mapping, text, out))).map_or(-1, |needed| {
        i32::try_from(needed).unwrap_or(-1)
    })
}

/// False if memory is refused.
#[unsafe(no_mangle)]
extern "C" fn Bun__isRightToLeftOrArabicNumber(code_point: u32) -> bool {
    matches!(
        catch_oom_at_entry(|| ubidi_get_class(code_point)).0,
        U_RIGHT_TO_LEFT | U_RIGHT_TO_LEFT_ARABIC | U_ARABIC_NUMBER
    )
}

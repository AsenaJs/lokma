//! The functions that `bun_core` calls: `string/immutable/icu_idna.rs` and `icu_properties.rs` there.

use crate::common::normalizer2::get_uts46_instance;
use crate::common::ubidi_props::ubidi_get_class;
use crate::common::unicode::uchar::{U_ARABIC_NUMBER, U_RIGHT_TO_LEFT, U_RIGHT_TO_LEFT_ARABIC};
use std::ffi::c_void;
use std::ptr::{from_ref, null, null_mut};

/// `UIDNAInfo`
#[repr(C)]
struct Info {
    size: i16,
    is_transitional_different: i8,
    reserved_b3: i8,
    errors: u32,
    reserved_i2: i32,
    reserved_i3: i32,
}

type Convert =
    unsafe extern "C" fn(*const c_void, *const u16, i32, *mut u16, i32, *mut Info, *mut i32) -> i32;

unsafe extern "C" {
    #[link_name = "uidna_openUTS46_79"]
    fn uidna_open_uts46(options: u32, status: *mut i32) -> *mut c_void;
    #[link_name = "uidna_nameToASCII_79"]
    fn uidna_name_to_ascii(
        idna: *const c_void,
        name: *const u16,
        length: i32,
        dest: *mut u16,
        capacity: i32,
        info: *mut Info,
        status: *mut i32,
    ) -> i32;
    #[link_name = "uidna_nameToUnicode_79"]
    fn uidna_name_to_unicode(
        idna: *const c_void,
        name: *const u16,
        length: i32,
        dest: *mut u16,
        capacity: i32,
        info: *mut Info,
        status: *mut i32,
    ) -> i32;
    #[link_name = "unorm2_isNormalized_79"]
    fn unorm2_is_normalized(
        norm2: *const c_void,
        text: *const u16,
        length: i32,
        status: *mut i32,
    ) -> i8;
}

/// Null on failure. What it returns is never closed.
#[unsafe(no_mangle)]
extern "C" fn Bun__UIDNA__open(options: u32) -> *mut c_void {
    let mut status = 0;
    // SAFETY: the status is a local variable.
    let idna = unsafe { uidna_open_uts46(options, &mut status) };
    if status <= 0 { idna } else { null_mut() }
}

/// Returns the length of the result, which is written to `out` if it fits in `capacity`.
///
/// # Safety
/// `idna` is from `Bun__UIDNA__open`, `name` has `length` units, and `out` has room for `capacity` units apart from it.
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
    let mut info = Info {
        size: size_of::<Info>() as i16,
        is_transitional_different: 0,
        reserved_b3: 0,
        errors: 0,
        reserved_i2: 0,
        reserved_i3: 0,
    };
    let convert: Convert = if to_ascii {
        uidna_name_to_ascii
    } else {
        uidna_name_to_unicode
    };
    // SAFETY: the caller's promises are those of ICU's functions, and the rest are local variables.
    let written = unsafe { convert(idna, name, length, out, capacity, &mut info, status) };
    *errors = info.errors;
    written
}

/// Null on failure.
#[unsafe(no_mangle)]
extern "C" fn Bun__UNormalizer2__uts46() -> *const c_void {
    get_uts46_instance().map_or(null(), |normalizer| from_ref(normalizer).cast())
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
    let mut status = 0;
    // SAFETY: the caller's promises are those of ICU's function.
    let is_normalized = unsafe { unorm2_is_normalized(normalizer, text, length, &mut status) };
    if status <= 0 { is_normalized } else { -1 }
}

#[unsafe(no_mangle)]
extern "C" fn Bun__isRightToLeftOrArabicNumber(code_point: u32) -> bool {
    matches!(
        ubidi_get_class(code_point),
        U_RIGHT_TO_LEFT | U_RIGHT_TO_LEFT_ARABIC | U_ARABIC_NUMBER
    )
}

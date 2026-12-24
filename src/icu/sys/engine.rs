//! What the JavaScript engine has tables for, and the language that it formats in.

use crate::sys::host::cstr_to_vec;
use bun_removable_features::{Feature, is_removed};
use std::ptr::null;
use std::sync::atomic::{AtomicBool, Ordering};

static HAS_ICU: AtomicBool = AtomicBool::new(false);

unsafe extern "C" {
    /// Whether the General_Category is a mark. `bun_core` asks the same function.
    safe fn Bun__isMark(code_point: u32) -> bool;
}

/// The locale of `setlocale`, from which `Intl` takes its default as JavaScriptCore does. It is `C` until native code of the program
/// sets one. The call only reads: the locale is null.
pub(crate) fn locale_of_process() -> Option<Vec<u8>> {
    unsafe { cstr_to_vec(libc::setlocale(libc::LC_CTYPE, null())) }
}

/// The language of [`locale_of_process`] in lower case, or `None` where it names none. It asks nothing of ICU's data.
pub fn language_of_process() -> Option<Vec<u8>> {
    let mut language = locale_of_process()?;
    let is_end = |byte: &u8| !byte.is_ascii_alphabetic();
    let length = language.iter().position(is_end).unwrap_or(language.len());
    language.truncate(length);
    language.make_ascii_lowercase();
    (!matches!(&language[..], b"" | b"c" | b"posix")).then_some(language)
}

/// Says that ICU is there. A cut leaves this function out together with ICU, and what stands in its place does nothing
/// (`scripts/build/lokma/cut-rules.ts`). It writes to a variable of its own, so that no other function has its code.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_icu_use() {
    HAS_ICU.store(true, Ordering::Relaxed);
}

/// Whether ICU is there. Nothing calls into it before this has said so: a program without it has an order and English of its own.
pub fn has_icu() -> bool {
    if is_removed(Feature::IntlLanguages) {
        return false;
    }
    lokma_icu_use();
    HAS_ICU.load(Ordering::Relaxed)
}

pub(crate) fn is_mark(c: u32) -> bool {
    Bun__isMark(c)
}

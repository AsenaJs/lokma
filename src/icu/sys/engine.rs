//! What the JavaScript engine has tables for, and the language that it formats in.

use crate::sys::host::cstr_to_vec;
use std::ptr::null;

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

pub(crate) fn is_mark(c: u32) -> bool {
    Bun__isMark(c)
}

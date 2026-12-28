//! What stands between `intl_format.rs` and ICU: whether ICU is there, whether the language that is asked for is there,
//! and English as far as it needs neither.
//!
//! An executable whose runtime was cut for its program (`src/lokma/cut`) has ICU only if the program can ask for a
//! language, and only the languages that it can name (`scripts/build/lokma/cut-rules.ts`). Nothing calls into ICU before
//! it is known to be there, and what was asked for and is not there is an error that names the language, never an answer
//! in another one.
//!
//! An executable that was trimmed and not cut (`src/trim`) has all of it or nothing: `Feature::IntlLanguages`.

use bun_core::strings;
use bun_icu::lokma::locale::{self, OWN};
use bun_removable_features::{Feature, is_removed, is_trimmed, removable_body};
use std::borrow::Cow;
use std::cell::Cell;
use std::sync::atomic::{AtomicBool, Ordering};

static HAS_ICU: AtomicBool = AtomicBool::new(false);

/// The languages of which a part was found to be missing. ICU remembers what it could not load and answers from the root
/// the next time, so nothing asks it again.
static LACKING: bun_core::Mutex<Vec<Vec<u8>>> = bun_core::Mutex::new(Vec::new());
/// Whether `LACKING` has one.
static IS_LACKING: AtomicBool = AtomicBool::new(false);

thread_local! {
    static LEFT_OUT: Cell<Option<Vec<u8>>> = const { Cell::new(None) };
}

/// Says that ICU is there. A cut leaves this function out together with ICU, and what stands in its place does nothing
/// (`scripts/build/lokma/cut-rules.ts`). It writes to a variable of its own, so that no other function has its code.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_icu_use() {
    HAS_ICU.store(true, Ordering::Relaxed);
}

/// Everything that calls ICU goes through here, once [`has_icu`] has said that it is there. A cut leaves this function out by its name
/// (`src/lokma/cut/conditions.txt`), and with it what only it refers to.
#[inline(never)]
pub(super) fn with_icu<T>(f: impl FnOnce() -> T) -> T {
    removable_body!(IntlLanguages, Abort, { f() })
}

pub(super) fn has_icu() -> bool {
    if is_removed(Feature::IntlLanguages) {
        return false;
    }
    lokma_icu_use();
    HAS_ICU.load(Ordering::Relaxed)
}

/// Whether files can replace the data of ICU, also those of English. Without ICU nothing reads them.
pub(super) fn reads_files() -> bool {
    has_icu() && with_icu(bun_icu::lokma::reads_files)
}

/// Whether the data of `language` are all there, as far as that is known.
pub(super) fn has_data(language: &[u8]) -> bool {
    has_icu()
        && !with_icu(|| bun_icu::is_language_removed(language))
        && !(IS_LACKING.load(Ordering::Acquire) && LACKING.lock().iter().any(|lacking| lacking == language))
}

/// A program that was trimmed for some languages (`--trim-locales`) ends where it asks for another one, as in Bun.
#[cold]
fn exit_without_language() -> ! {
    bun_core::Output::err_generic(
        "the locale data this program needs was removed by --trim. Add the locale to compile.trim.locales to keep it.",
        (),
    );
    bun_core::Global::exit(70);
}

fn note_left_out(language: &[u8]) {
    if is_trimmed() && !is_removed(Feature::IntlLanguages) {
        exit_without_language();
    }
    LEFT_OUT.set(Some(language.to_vec()));
}

/// The language of a tag.
pub(super) fn language_of(tag: &[u8]) -> &[u8] {
    strings::split_once_char(tag, b'-').map_or(tag, |(language, _)| language)
}

/// The language of the locale with this number.
pub(super) fn language_of_locale(id: u32) -> &'static [u8] {
    language_of(locale::tag(id).as_bytes())
}

/// The first of the tags, each of which is followed by a NUL.
pub(super) fn first_tag(tags: &[u8]) -> &[u8] {
    strings::split_once_char(tags, 0).map_or(tags, |(first, _)| first)
}

/// The language that the first of the tags asks for, or without one that of the process: English, unless native code of the
/// program has called `setlocale`.
pub(super) fn language_asked(tags: &[u8]) -> Cow<'_, [u8]> {
    match first_tag(tags) {
        b"" => bun_icu::language_of_process().map_or(Cow::Borrowed(b"en"), Cow::Owned),
        tag => Cow::Borrowed(language_of(tag)),
    }
}

/// Whether there are no tags, or the first one is `en` or `en-US`: our tables answer all that ICU would.
pub(super) fn is_english(tag: &[u8]) -> bool {
    [&b""[..], b"en", b"en-US"].iter().any(|english| tag.eq_ignore_ascii_case(english))
}

/// Calls ICU for `language`. `None` if ICU, the language or a part of it that was asked for has been left out:
/// [`Bun__intlLeftOut`] then says the language. ICU falls back to English for a language that it does not know, so what
/// is missing of English does not count for another one.
pub(super) fn ask_icu<T>(language: &[u8], f: impl FnOnce() -> T) -> Option<T> {
    if !has_data(language) {
        note_left_out(language);
        return None;
    }
    bun_icu::take_removed();
    let result = with_icu(f);
    let Some(item) = bun_icu::take_removed() else {
        return Some(result);
    };
    let lacking = with_icu(|| bun_icu::language_of_item(&item));
    if language != b"en" && lacking == Some(&b"en"[..]) {
        return Some(result);
    }
    let lacking = lacking.unwrap_or(language);
    LACKING.lock().push(lacking.to_vec());
    IS_LACKING.store(true, Ordering::Release);
    note_left_out(lacking);
    None
}

/// Whether the locale with this number can be formatted: one that `bun_intl` formats needs nothing of ICU.
pub(super) fn has_locale(id: u32) -> bool {
    if id == 0 || id & OWN != 0 {
        return true;
    }
    let language = language_of_locale(id);
    let is_there = has_data(language);
    if !is_there {
        note_left_out(language);
    }
    is_there
}

/// Copies the language that was asked for and has been left out to `out`, once, and returns its length, or 0 if nothing
/// was left out.
///
/// # Safety
/// `out` has room for `capacity` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlLeftOut(out: *mut u8, capacity: usize) -> usize {
    let Some(language) = LEFT_OUT.take() else {
        return 0;
    };
    let length = language.len().min(capacity);
    unsafe { std::ptr::copy_nonoverlapping(language.as_ptr(), out, length) };
    length
}

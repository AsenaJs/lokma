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
    let has_icu = !is_removed(Feature::IntlLanguages) && {
        lokma_icu_use();
        HAS_ICU.load(Ordering::Relaxed)
    };
    if !has_icu {
        say_once_which_files_are_ignored();
    }
    has_icu
}

/// The warning of [`has_icu`], also for an executable that has ICU and cannot read the files with what was left to it.
pub fn say_once_which_files_are_ignored() {
    static HAS_LOOKED: AtomicBool = AtomicBool::new(false);
    if !HAS_LOOKED.load(Ordering::Relaxed) && !HAS_LOOKED.swap(true, Ordering::Relaxed) {
        say_which_files_are_ignored();
    }
}

/// The package of ICU's data, a folder or a file with `.dat` behind the name.
const PACKAGE: &[u8] = b"icudt79l";
const TIME_ZONE_FILES: [&[u8]; 4] = [
    b"zoneinfo64.res",
    b"timezoneTypes.res",
    b"windowsZones.res",
    b"metaZones.res",
];

/// Whether ICU would find data of its package by `ICU_DATA`, a list of directories and packages: `candidate_paths` in
/// `common/udata.rs`. The folder of the package itself stands for the one around it.
fn finds_package(list: &[u8]) -> bool {
    bun_core::strings::split(list, b":").any(|directory| {
        if let Some(stem) = directory.strip_suffix(b".dat") {
            return bun_paths::basename(stem) == PACKAGE && bun_sys::exists(directory);
        }
        let parent = directory
            .strip_suffix(PACKAGE)
            .filter(|parent| parent.len() > 1 && parent.ends_with(b"/"));
        let parent = parent.unwrap_or(directory);
        let separator: &[u8] = if parent.ends_with(b"/") { b"" } else { b"/" };
        let package = [parent, separator, PACKAGE].concat();
        !directory.is_empty()
            && (bun_sys::exists(&package) || bun_sys::exists(&[&package[..], b".dat"].concat()))
    })
}

/// The same for `ICU_TIMEZONE_FILES_DIR`, a list of directories with the files themselves.
fn finds_time_zones(list: &[u8]) -> bool {
    bun_core::strings::split(list, b":").any(|directory| {
        let is_there = |name: &&[u8]| bun_sys::exists(&[directory, b"/", name].concat());
        !directory.is_empty()
            && !directory.ends_with(b".dat")
            && TIME_ZONE_FILES.iter().any(is_there)
    })
}

/// Two variables name files that replace the data of ICU, such as newer rules of time zones. Nothing reads them without ICU, so an
/// executable whose build has left it out says so, once and only where such a file is.
#[cold]
#[inline(never)]
fn say_which_files_are_ignored() {
    let variables: [(&bun_core::ZStr, fn(&[u8]) -> bool); 2] = [
        (bun_core::zstr!("ICU_DATA"), finds_package),
        (bun_core::zstr!("ICU_TIMEZONE_FILES_DIR"), finds_time_zones),
    ];
    for (variable, finds) in variables {
        if finds(bun_core::getenv_z(variable).unwrap_or_default()) {
            bun_core::warn!(
                "{} is ignored by this executable, because the data of languages were left out. To keep them, build with --keep=locale:en",
                bun_core::BStr::new(variable.as_bytes())
            );
        }
    }
}

pub(crate) fn is_mark(c: u32) -> bool {
    Bun__isMark(c)
}

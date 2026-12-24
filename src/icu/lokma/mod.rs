//! What Lokma formats with ICU: every language but English, and English with a calendar, digits or zone names that the
//! tables of `bun_intl` do not have. `src/jsc/intl_format.rs` calls it with the options of `bun_intl`.
//!
//! ECMA-402 says what the options mean, the rest follows JavaScriptCore: which skeletons and patterns ICU is asked for,
//! and which of its spaces are written as U+0020. The files of `capi/` say at each function which forms are accepted.

#![forbid(unsafe_code)]

pub mod ask;
pub mod collation;
pub mod date;
pub mod info;
pub mod locale;
pub mod names;
pub mod number;
mod recent;
pub mod segments;
pub mod text;
pub mod words;

use crate::common::memory::catch_oom_at_entry;
use crate::common::udata::bundle_may_be_replaced;
use crate::common::utypes::{U_MEMORY_ALLOCATION_ERROR, UErrorCode};
use std::sync::OnceLock;

/// ICU could not do it: the data of the language are missing, or memory was refused.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Failed(pub i32);

/// Whether `ICU_DATA` or `ICU_TIMEZONE_FILES_DIR` names files, which can replace the data of every language. Then English comes
/// here too.
pub fn reads_files() -> bool {
    static READS: OnceLock<bool> = OnceLock::new();
    #[cold]
    #[inline(never)]
    fn find_out() -> bool {
        run(|| bundle_may_be_replaced(b"zoneinfo64")).is_ok_and(|reads| *READS.get_or_init(|| reads))
    }
    match READS.get() {
        Some(&reads) => reads,
        None => find_out(),
    }
}

/// Runs what calls ICU. A refused allocation is an error, whatever the work made of it.
fn run<T>(f: impl FnOnce() -> Result<T, UErrorCode>) -> Result<T, Failed> {
    match catch_oom_at_entry(f) {
        (_, true) => Err(Failed(U_MEMORY_ALLOCATION_ERROR.0)),
        (result, false) => result.map_err(|code| Failed(code.0)),
    }
}

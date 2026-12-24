//! The variables of the environment that turn on HTTP/2 and HTTP/3 for `fetch`, in an executable whose runtime was cut for its
//! program (`src/lokma/cut`). The build cannot see them. Without the part the request goes on as without the variable, and a
//! line on stderr says so.

use core::sync::atomic::{AtomicBool, Ordering};
use std::sync::Once;

use bun_core::env_var::feature_flag;

static HAS_HTTP2: AtomicBool = AtomicBool::new(false);

/// Says that HTTP/2 is there. A cut leaves this function out together with it, and what stands in its place does nothing
/// (`scripts/build/lokma/cut-rules.ts`). It writes to a variable of its own, so that no other function has its code.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_http2_use() {
    HAS_HTTP2.store(true, Ordering::Relaxed);
}

/// Whether HTTP/2 is there.
pub fn has_http2() -> bool {
    lokma_http2_use();
    HAS_HTTP2.load(Ordering::Relaxed)
}

/// Whether the variable asks `fetch` to offer HTTP/2, and it is there.
pub(crate) fn offers_http2_by_variable() -> bool {
    let is_asked = feature_flag::BUN_FEATURE_FLAG_EXPERIMENTAL_HTTP2_CLIENT
        .get()
        .unwrap_or(false);
    if !is_asked {
        return false;
    }
    let is_there = has_http2();
    if !is_there {
        static ONCE: Once = Once::new();
        ONCE.call_once(|| {
            bun_core::warn!(
                "BUN_FEATURE_FLAG_EXPERIMENTAL_HTTP2_CLIENT is ignored by this executable, because HTTP/2 was left out. To keep it, build with --keep=q:h2"
            );
        });
    }
    is_there
}

/// Says that the variable for HTTP/3 does nothing. To be called where HTTP/3 was left out.
pub(crate) fn warn_of_http3_variable() {
    let is_asked = feature_flag::BUN_FEATURE_FLAG_EXPERIMENTAL_HTTP3_CLIENT
        .get()
        .unwrap_or(false);
    if is_asked && bun_removable_features::is_cut() {
        static ONCE: Once = Once::new();
        ONCE.call_once(|| {
            bun_core::warn!(
                "BUN_FEATURE_FLAG_EXPERIMENTAL_HTTP3_CLIENT is ignored by this executable, because HTTP/3 was left out. To keep it, build with --keep=q:h3"
            );
        });
    }
}

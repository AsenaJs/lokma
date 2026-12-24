//! The compression of WebSocket messages in an executable whose runtime was cut for its program (`src/lokma/cut`).

use core::sync::atomic::{AtomicBool, Ordering};

use bun_jsc::{JSGlobalObject, JsResult};

static HAS_COMPRESSION: AtomicBool = AtomicBool::new(false);

/// Says that the compression is there. A cut leaves this function out together with it, and what stands in its place does
/// nothing (`scripts/build/lokma/cut-rules.ts`). It writes to a variable of its own, so that no other function has its code.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_compression_use() {
    HAS_COMPRESSION.store(true, Ordering::Relaxed);
}

/// Throws if a server turns on a compression that was left out. The build keeps it for the word `perMessageDeflate`, which
/// a program that reads its options from a file does not have.
pub(super) fn refuse_without_compression(global: &JSGlobalObject) -> JsResult<()> {
    lokma_compression_use();
    if HAS_COMPRESSION.load(Ordering::Relaxed) {
        return Ok(());
    }
    Err(global.throw_type_error(format_args!(
        "perMessageDeflate was left out of this executable. To keep it, build with --keep=q:perMessageDeflate"
    )))
}

//! The compression of WebSocket messages in an executable whose runtime was cut for its program (`src/lokma/cut`).

use core::sync::atomic::{AtomicBool, Ordering};

use bun_jsc::{JSGlobalObject, JsResult};

/// Says that the compression is there. A cut leaves this function out together with it, and what stands in its place does
/// nothing (`scripts/build/lokma/cut-rules.ts`).
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_compression_use(is_there: &AtomicBool) {
    is_there.store(true, Ordering::Relaxed);
}

/// Throws if a server turns on a compression that was left out. The build keeps it for the word `perMessageDeflate`, which
/// a program that reads its options from a file does not have.
pub(super) fn refuse_without_compression(global: &JSGlobalObject) -> JsResult<()> {
    let is_there = AtomicBool::new(false);
    lokma_compression_use(&is_there);
    if is_there.load(Ordering::Relaxed) {
        return Ok(());
    }
    Err(global.throw_type_error(format_args!(
        "perMessageDeflate was left out of this executable. To keep it, build with --keep=q:perMessageDeflate"
    )))
}

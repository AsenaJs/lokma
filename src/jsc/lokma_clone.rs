//! The structured clone in an executable whose runtime was cut for its program (`src/lokma/cut`).

use core::sync::atomic::{AtomicBool, Ordering};

use crate::{JSGlobalObject, JsResult};

static HAS_CLONE: AtomicBool = AtomicBool::new(false);

/// Says that the structured clone is there. A cut leaves this function out together with it, and what stands in its place does
/// nothing (`scripts/build/lokma/cut-rules.ts`). It writes to a variable of its own, so that no other function has its code.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_clone_use() {
    HAS_CLONE.store(true, Ordering::Relaxed);
}

fn has_clone() -> bool {
    lokma_clone_use();
    HAS_CLONE.load(Ordering::Relaxed)
}

/// Throws if `Bun.spawn` gets an `ipc` whose name comes out of data, so that the build has not seen it. Without the
/// structured clone the first message of the child would end the program.
pub fn refuse_ipc_without_clone(global: &JSGlobalObject) -> JsResult<()> {
    if has_clone() {
        return Ok(());
    }
    Err(global.throw_type_error(format_args!(
        "ipc of Bun.spawn was left out of this executable. To keep it, build with --keep=q:ipc"
    )))
}

/// Throws if the structured clone was left out. The build keeps it for the word `detail`, which a program that reads the
/// options of `performance.mark()` from a file does not have.
pub(crate) fn refuse_without_clone(global: &JSGlobalObject) -> JsResult<()> {
    if has_clone() {
        return Ok(());
    }
    Err(global.throw_type_error(format_args!(
        "structuredClone was left out of this executable. To keep it, build with --keep=g:structuredClone"
    )))
}

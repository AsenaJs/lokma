//! Whether the React Compiler is in this executable. A cut one (`src/lokma/cut`) has it only if its program has the word
//! `reactCompiler`. What is left out is the one function that compiles, `maybe_compile_pending`, and what only it reaches. The
//! parser asks as ever which functions there are to compile, and before it hands one over it asks here. So a build whose
//! options come out of data ends with an error of the file, and a file without such a function is built as ever.

use core::sync::atomic::{AtomicBool, Ordering};

pub const MESSAGE: &[u8] = b"the React Compiler was left out of this executable because the program doesn't ask for it by name. To keep it, build with --keep=q:reactCompiler";

static HAS_COMPILER: AtomicBool = AtomicBool::new(false);

/// Says that the compiler is there. A cut leaves this function out together with it, and what stands in its place does nothing
/// (`scripts/build/lokma/cut-rules.ts`). It writes to a variable of its own, so that no other function has its code.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_react_compiler_use() {
    HAS_COMPILER.store(true, Ordering::Relaxed);
}

#[inline(never)]
pub fn is_left_out() -> bool {
    lokma_react_compiler_use();
    !HAS_COMPILER.load(Ordering::Relaxed)
}

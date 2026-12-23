//! The start of an executable whose runtime was cut for its program (`src/lokma/cut`).

use core::sync::atomic::{AtomicBool, Ordering};

use bun_core::{Global, Output};

static READS_OPTIONS: AtomicBool = AtomicBool::new(false);

/// Says that the parser of options is there. A cut leaves this function out together with the parser, and what stands in
/// its place does nothing (`scripts/build/lokma/cut-rules.ts`).
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_options_use() {
    READS_OPTIONS.store(true, Ordering::Relaxed);
}

/// Ends a program that finds options in `BUN_OPTIONS`, `count` words of them, and has no parser for them. The build keeps
/// the parser for `--compile-exec-argv`, whose options are in the executable.
pub(crate) fn refuse_options_that_nobody_reads(count: usize) {
    if count == 0 {
        return;
    }
    lokma_options_use();
    if !READS_OPTIONS.load(Ordering::Relaxed) {
        Output::err_generic(
            "BUN_OPTIONS is set, and the part that reads it was left out of this executable. Unset it, or build with --keep=build:options",
            (),
        );
        Global::exit(1);
    }
}

static HAS_COMMAND_LINE: AtomicBool = AtomicBool::new(false);

/// Says that the command line is there. Every cut leaves this function out, as `lokma_options_use` without the parser.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_command_line_use() {
    HAS_COMMAND_LINE.store(true, Ordering::Relaxed);
}

/// Ends an executable that is started with `BUN_BE_BUN=1` and whose runtime was cut, so that it cannot be `bun`.
pub(crate) fn refuse_to_be_bun_without_command_line() {
    lokma_command_line_use();
    if !HAS_COMMAND_LINE.load(Ordering::Relaxed) {
        Output::err_generic(
            "BUN_BE_BUN is set, and the command line was left out of this executable. Unset it, or build with --no-trim",
            (),
        );
        Global::exit(1);
    }
}

/// Whether a part of the runtime is gone, which options may need: a cut runtime does not count as trimmed.
pub(crate) fn is_cut() -> bool {
    bun_removable_features::is_removed(bun_removable_features::Feature::Bundler)
}

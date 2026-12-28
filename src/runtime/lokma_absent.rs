//! What Lokma does not have and what only Rust can answer: quickjs-ng has no debugger, and there is no ahead-of-time compiler. The functions
//! that `bun_aot` declares stand in the place of src/aot/linked.rs, which needs the compiler; the C ones are in src/quickjs/glue/absent_compiler.c.

use core::sync::atomic::{AtomicBool, Ordering};

use bun_aot::engine::RejectedOptionWord;
use bun_jsc::debugger::{Debugger, Mode, Wait};

/// `--inspect`, its relatives and `BUN_INSPECT`: one sentence, and the program runs. One that would wait for a debugger ends instead, as Bun ends
/// when the debugger cannot start. `BUN_INSPECT_CONNECT_TO` is set for every program of a terminal and says nothing, as when nobody listens there.
pub(crate) fn refuse_debugger(debugger: &Debugger, asked_by: &str) {
    static SAID: AtomicBool = AtomicBool::new(false);
    if debugger.mode == Mode::Connect {
        return;
    }
    bun_jsc::runtime_transpiler_cache::IS_DISABLED.store(true, Ordering::Relaxed);
    if SAID.swap(true, Ordering::Relaxed) {
        return;
    }
    let waits = debugger.wait_for_connection.get() == Wait::Forever;
    bun_core::warn!(
        "{}: Lokma has no debugger, quickjs-ng cannot step through code",
        asked_by
    );
    bun_core::Output::flush();
    if waits {
        bun_core::Global::exit(1);
    }
}

#[bun_core::define_linked(bun_aot)]
fn bun_aot_check_option_word(
    _earlier_words: &[Box<[u8]>],
    word: &[u8],
) -> Result<(), RejectedOptionWord> {
    Err(RejectedOptionWord {
        word: word.to_vec(),
        sentence: b"Lokma has no ahead-of-time compiler".to_vec(),
    })
}

/// The compiler's log of the time that a part of a build took: there is no such part.
#[bun_core::define_linked(bun_aot)]
fn bun_aot_log_part_outside_stages(_name: &str) {}

/// The built-ins that the test runner replaces, by the numbers of the compiler's table: there is no table.
#[bun_core::define_linked(bun_aot)]
fn bun_aot_globals_that_a_window_replaces() -> Vec<u32> {
    Vec::new()
}

/// As [`bun_aot_globals_that_a_window_replaces`].
#[bun_core::define_linked(bun_aot)]
fn bun_aot_lists_laid_anew_between_test_files() -> Vec<u32> {
    Vec::new()
}

/// Asked about a test file of an executable with compiled code, which Lokma does not make: the compiler's reader of imports is not there.
#[bun_core::define_linked(bun_aot)]
fn bun_aot_imports_vitest(_path: &[u8], _text: &[u8]) -> bool {
    false
}

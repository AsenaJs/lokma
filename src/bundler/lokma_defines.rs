//! The defines of a runtime that cannot transpile.

use core::sync::atomic::{AtomicBool, Ordering};

static ARE_READ: AtomicBool = AtomicBool::new(true);

/// To be called before the first transpiler is configured in an executable whose transpiler was left out. The resolver uses a
/// `Transpiler` as well, and that one would read the value of `NODE_ENV` for code that nobody transpiles, with a parser that
/// is not there.
pub fn say_that_nobody_reads_them() {
    ARE_READ.store(false, Ordering::Relaxed);
}

pub(crate) fn are_read() -> bool {
    ARE_READ.load(Ordering::Relaxed)
}

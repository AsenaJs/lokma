//! `isatty` of `node:tty`.

use bun_sys::Fd;

/// False for a call without an argument.
pub(crate) fn isatty(fd: Option<i32>) -> bool {
    fd.is_some_and(|fd| bun_sys::isatty(Fd::from_crt(fd)))
}

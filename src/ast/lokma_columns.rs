//! How many columns of a terminal a text takes, for the mark under an error.

use bun_core::strings::visible::width::exclude_ansi_colors;
use std::sync::OnceLock;

static COLUMNS: OnceLock<fn(&[u8]) -> usize> = OnceLock::new();

/// Gives [`columns`] the tables of the widths. A cut leaves this function out together with them where no part of the program
/// reads a text whose errors show a line of it, and what stands in its place does nothing (`src/lokma/cut/conditions.txt`).
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_columns_use() {
    _ = COLUMNS.set(exclude_ansi_colors::utf8);
}

/// Without the tables each character takes one column.
pub(crate) fn columns(text: &[u8]) -> usize {
    lokma_columns_use();
    match COLUMNS.get() {
        Some(columns) => columns(text),
        None => text.iter().filter(|&&byte| byte & 0xC0 != 0x80).count(),
    }
}

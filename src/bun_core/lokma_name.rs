//! How the program speaks of itself: the version of Lokma, and `lokma` instead of `bun` in help texts.
//!
//! The name that the program is started by decides. As `bun` or `bunx`, which is what the scripts of a `package.json` do
//! (`src/install/lokma_links.rs`), it answers as the Bun that it stands in for, so that programs which ask for the version of
//! Bun go on working. `BUN_BE_BUN=1` asks for the same, under any name. Otherwise it is Lokma.

use core::sync::atomic::{AtomicBool, Ordering};
use std::borrow::Cow;
use std::sync::OnceLock;

use crate::Global;
pub use crate::lokma_words::ISSUES;
use crate::lokma_words::words;

/// The one place that holds the number. The file is a string literal for Rust and for C, and JSON for the npm package.
pub const VERSION: &str = include!("../lokma/version.json");

const VERSION_LINE: &str = const_format::concatcp!(VERSION, "\n");

/// `0.1.0+abcdefghi`
const REVISION: &str = if crate::env::GIT_SHA.is_empty() {
    VERSION
} else {
    const_format::concatcp!(VERSION, "+", crate::env::GIT_SHA_SHORT)
};

/// Whether the program is asked to be Bun: by its name, or by `BUN_BE_BUN=1`, which makes a compiled program the command line.
pub fn is_called_bun() -> bool {
    has_name_of_bun() || crate::env_var::feature_flag::BUN_BE_BUN::get().unwrap_or(false)
}

/// Whether the program was started by a name that begins with `bun`.
pub fn has_name_of_bun() -> bool {
    crate::argv_if_initialized()
        .get(0)
        .is_some_and(|name| is_name_of_bun(name.as_bytes()))
}

fn is_name_of_bun(path: &[u8]) -> bool {
    let is_separator = |byte: &u8| *byte == b'/' || (cfg!(windows) && *byte == b'\\');
    let start = path.iter().rposition(is_separator).map_or(0, |at| at + 1);
    path[start..].starts_with(b"bun")
}

/// What `--version` prints, with the end of the line.
pub fn version_line() -> &'static str {
    match is_called_bun() {
        true => Global::package_json_version_nl,
        false => VERSION_LINE,
    }
}

/// What `--revision` prints.
pub fn revision() -> &'static str {
    match is_called_bun() {
        true => Global::package_json_version_with_revision,
        false => REVISION,
    }
}

static PRINTS_HELP: AtomicBool = AtomicBool::new(false);

/// [`words`], once a help text has begun. An executable without the command line has no help text, and through this it does not
/// carry [`words`] either.
static WORDS: OnceLock<fn(&[u8]) -> Vec<u8>> = OnceLock::new();

/// From here to the end of the guard, what goes through `Output::pretty!` is a help text.
#[must_use]
pub struct HelpText {
    was_on: bool,
}

/// Begins a help text. `src/bun_core/output.rs` gives it to [`in_help`].
pub fn help_text() -> HelpText {
    WORDS.get_or_init(|| words);
    HelpText {
        was_on: PRINTS_HELP.swap(!is_called_bun(), Ordering::Relaxed),
    }
}

impl Drop for HelpText {
    fn drop(&mut self) {
        PRINTS_HELP.store(self.was_on, Ordering::Relaxed);
    }
}

/// Whether a help text is being printed.
pub(crate) fn is_help() -> bool {
    PRINTS_HELP.load(Ordering::Relaxed)
}

/// `text` in the words of Lokma if it belongs to a help text.
pub(crate) fn in_help(text: &[u8]) -> Cow<'_, [u8]> {
    match WORDS.get() {
        Some(words) if is_help() => Cow::Owned(words(text)),
        _ => Cow::Borrowed(text),
    }
}

/// `text` of a file that `lokma init` writes, before the name of the project is put in: a Markdown file, which speaks to
/// people or agents, in the words of Lokma.
pub fn words_of_file<'a>(name: &[u8], text: &'a [u8]) -> Cow<'a, [u8]> {
    if is_called_bun() || !(name.ends_with(b".md") || name.ends_with(b".mdc")) {
        return Cow::Borrowed(text);
    }
    Cow::Owned(words(text))
}

/// The same for the rules for agents. The other Markdown file, `README.md`, holds the name of the project already.
pub fn words_of_rule<'a>(name: &[u8], text: &'a [u8]) -> Cow<'a, [u8]> {
    match name.ends_with(b"README.md") {
        true => Cow::Borrowed(text),
        false => words_of_file(name, text),
    }
}

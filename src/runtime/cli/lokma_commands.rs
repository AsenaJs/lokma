//! Commands of Bun that would do something for Bun, and what Lokma says instead.

use bun_core::lokma_name::{ISSUES, VERSION, has_name_of_bun};
use bun_core::{Global, Output, pretty, pretty_errorln};

const UPDATE: &str = "npm install -g @asenajs/lokma@latest";

/// `lokma upgrade`: the command of Bun would fetch Bun and put it in the place of Lokma.
pub(crate) fn say_how_to_update() {
    pretty_errorln!(
        "<r><red>error<r><d>:<r> Lokma {} does not update itself. To get the latest version, run:\n\n  <b><cyan>{}<r>\n\nThe packages of a project are updated by <b><cyan>lokma update<r>.\n",
        VERSION,
        UPDATE,
    );
    Global::exit(1);
}

/// `lokma upgrade --help`, under the name `bun` too: the help of Bun promises an update that never comes.
pub(crate) fn print_help_of_upgrade() {
    pretty!(
        "<b>Usage<r>: <b><green>lokma upgrade<r>\n  Say how Lokma is updated. It does not update itself:\n\n  <b><cyan>{}<r>\n",
        UPDATE,
    );
    Output::flush();
}

/// `lokma discord`: the server is the one of Bun.
pub(crate) fn say_where_to_ask() {
    pretty_errorln!(
        "<r><red>error<r><d>:<r> Lokma has no Discord server. Questions and bugs: <cyan>{}<r>",
        ISSUES,
    );
    Global::exit(1);
}

/// `lokma completions`: the scripts are written for a command `bun`, and would take the place of those of a real Bun, together
/// with a `bunx` that starts Lokma. Started by the name `bun`, it does what Bun does. `BUN_BE_BUN=1` is not enough: the
/// `bunx` would start the compiled program, without the variable.
pub(crate) fn say_that_completions_are_missing() {
    if has_name_of_bun() {
        return;
    }
    pretty_errorln!(
        "<r><red>error<r><d>:<r> Lokma {} has no completions for shells yet",
        VERSION,
    );
    Global::exit(1);
}

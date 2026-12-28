//! The files of the programs that this process has built which use their own `__filename`. The record that
//! `src/standalone_graph/lokma_own_sources.rs` puts into an executable says of each that a `fork()` of it starts the program
//! again. Each build has its own list: [`take`] empties the one of the thread that linked it, and [`hand_on`] gives it to the
//! thread that writes the executable. A path of an earlier build would start a later program again for a file that it does
//! not have.

use std::cell::RefCell;

use bun_ast::PartTag;

use crate::LinkerContext;
use crate::mal_prelude::*;

std::thread_local! {
    static SOURCES: RefCell<Vec<Box<[u8]>>> = const { RefCell::new(Vec::new()) };
}

/// Notes the files of an executable whose parser has declared `__filename` for them.
pub(crate) fn note_sources(c: &LinkerContext) {
    if !c.options.compile_mode.is_executable() {
        return;
    }
    let sources = c.parse_graph().input_files.items_source();
    let parts = c.graph.ast.items_parts();
    let declares_filename = |index: usize| {
        parts[index]
            .as_slice()
            .iter()
            .filter(|part| part.tag == PartTag::DirnameFilename)
            .flat_map(|part| part.declared_symbols.refs())
            .any(|&declared| {
                (c.graph.symbols.get_const(declared))
                    .is_some_and(|symbol| symbol.original_name == b"__filename")
            })
    };
    let reachable = c.graph.reachable_files.iter();
    let indices = reachable.map(|index| index.get() as usize);
    let paths = indices
        .filter(|&index| declares_filename(index))
        .map(|index| Box::from(sources[index].path.text));
    SOURCES.with_borrow_mut(|noted| noted.extend(paths));
}

/// What was noted on this thread since the last call.
pub fn take() -> Vec<Box<[u8]>> {
    SOURCES.take()
}

/// Makes `sources` what the next `take` of this thread gives.
pub fn hand_on(sources: Vec<Box<[u8]>>) {
    SOURCES.set(sources);
}

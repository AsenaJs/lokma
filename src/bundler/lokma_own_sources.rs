//! The files of the programs that this process has built which use their own `__filename`. The record that
//! `src/standalone_graph/lokma_own_sources.rs` puts into an executable says of each that a `fork()` of it starts the program
//! again. The list is one for all builds of the process: a path too many only lets one build answer as it did before the
//! record, a path too few would refuse the `__filename` of a program.

use std::collections::BTreeSet;

use bun_ast::PartTag;

use crate::LinkerContext;
use crate::mal_prelude::*;

static SOURCES: bun_threading::Guarded<BTreeSet<Box<[u8]>>> =
    bun_threading::Guarded::new(BTreeSet::new());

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
    SOURCES.lock().extend(paths);
}

pub fn noted() -> Vec<Box<[u8]>> {
    SOURCES.lock().iter().cloned().collect()
}

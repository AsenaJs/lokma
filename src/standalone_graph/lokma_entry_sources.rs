//! The source paths of the entry points of an executable that was built with `--aot` and runs only what was compiled into
//! it. Bun keeps them in the record of the program that it compiled ahead of time, which Lokma does not make, and finds an
//! entry point by them: `fork(__filename)`, `new Worker(__filename)` and `require(__filename)` name the module in the
//! executable.
//!
//! The record ends right before the text of `--compile-exec-argv`: for each entry point the `u32` offset and length of the
//! name of its module and then of its source path, then the `u32` count of entry points. `Flags::HAS_ENTRY_SOURCES` says
//! that it is there.

use core::mem::size_of;

use bun_bundler::options::{self, OutputFile};
use bun_core::{StringPointer, bytes_at};

use crate::StandaloneModuleGraph::{Flags, StandaloneModuleGraph};

const ENTRY_SIZE: usize = 4 * size_of::<u32>();

fn is_entry_point(output_file: &OutputFile) -> bool {
    output_file.output_kind == options::OutputKind::EntryPoint
        && (output_file.side.is_none() || output_file.side == Some(options::Side::Server))
}

/// Reserves what `append` writes for `output_file`.
pub(crate) fn count(
    string_builder: &mut bun_core::StringBuilder,
    output_file: &OutputFile,
    flags: Flags,
) {
    if flags.contains(Flags::RUNS_ONLY_COMPILED_CODE) && is_entry_point(output_file) {
        string_builder.count_z(&output_file.src_path);
        string_builder.cap += ENTRY_SIZE + size_of::<u32>();
    }
}

/// Writes the record, which has to be the last thing before the text of `--compile-exec-argv`, and gives the flag that
/// says so. `modules`: the name of each module of the graph and the file that it was made from. An executable that can
/// load code from disk gets the record of `lokma_own_sources.rs` there, with `own_sources` as its `count` gave them.
pub(crate) fn append<'f>(
    string_builder: &mut bun_core::StringBuilder,
    modules: impl Iterator<Item = (StringPointer, &'f OutputFile)>,
    own_sources: &[Box<[u8]>],
    flags: Flags,
) -> Flags {
    if !flags.contains(Flags::RUNS_ONLY_COMPILED_CODE) {
        return crate::lokma_own_sources::append(string_builder, modules, own_sources, flags);
    }
    let mut record = Vec::new();
    for (name, output_file) in modules.filter(|(_, output_file)| is_entry_point(output_file)) {
        let source = string_builder.append_count_z(&output_file.src_path);
        for word in [name.offset, name.length, source.offset, source.length] {
            record.extend_from_slice(&word.to_le_bytes());
        }
    }
    if record.is_empty() {
        return Flags::default();
    }
    record.extend_from_slice(&((record.len() / ENTRY_SIZE) as u32).to_le_bytes());
    let _ = string_builder.append_count(&record);
    Flags::HAS_ENTRY_SOURCES
}

/// A part of the payload of `graph`. Only for what `append` here or in `lokma_own_sources.rs` wrote and names: it lies
/// outside of the bytecode, which the engine may write to, so a shared slice of it is sound.
pub(crate) fn part(
    graph: &'static StandaloneModuleGraph,
    offset: usize,
    length: usize,
) -> Option<&'static [u8]> {
    let end = offset.checked_add(length)?;
    if end > graph.bytes.len() {
        return None;
    }
    Some(unsafe { core::slice::from_raw_parts(graph.bytes.cast::<u8>().add(offset), length) })
}

fn word(graph: &'static StandaloneModuleGraph, offset: usize) -> Option<usize> {
    let bytes = part(graph, offset, size_of::<u32>())?;
    Some(u32::from_le_bytes(bytes_at(bytes, 0)) as usize)
}

/// The module of this executable that was made from the entry point at `source`, if the executable knows its sources.
pub fn module_built_from(source: &[u8]) -> Option<&'static [u8]> {
    let graph = StandaloneModuleGraph::get_ref()?;
    if !graph.flags.contains(Flags::HAS_ENTRY_SOURCES) {
        return None;
    }
    let after_count = graph.compile_exec_argv.len() + 1 + size_of::<u32>();
    let end = graph.bytes.len().checked_sub(after_count)?;
    let text = |at: usize| part(graph, word(graph, at)?, word(graph, at + size_of::<u32>())?);
    let name = (1..=word(graph, end)?).find_map(|index| {
        let entry = end.checked_sub(index.checked_mul(ENTRY_SIZE)?)?;
        (text(entry + ENTRY_SIZE / 2)? == source).then(|| text(entry))?
    })?;
    graph.files.get(name).map(|file| file.name)
}

impl StandaloneModuleGraph {
    /// Whether an embedded file of this executable can be opened and found by `realpath`, as in an executable that Bun
    /// compiled ahead of time. Lokma does that for what was built with `--aot`.
    pub fn opens_embedded_files(&self) -> bool {
        self.compiled_program.is_some() || self.flags.contains(Flags::RUNS_ONLY_COMPILED_CODE)
    }
}

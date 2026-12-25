//! Which entry points export nothing, for the cut (`src/runtime/cli/lokma_cut.rs`): `bun:main` can serve what an entry point
//! exports, and a program that has nothing to serve needs no server.

use bun_ast::symbol;

use crate::Graph::InputFileColumns as _;
use crate::LinkerContext;
use crate::linker_graph::js_meta::JSMetaColumns as _;
use crate::bundled_ast::BundledAstColumns as _;
use crate::options::OutputFormat;

static WITHOUT_EXPORTS: bun_threading::Guarded<Vec<Box<[u8]>>> = bun_threading::Guarded::new(Vec::new());

/// Whether the linker has seen that the entry point with this path exports an empty object that nobody else gets.
pub fn exports_nothing(path: &[u8]) -> bool {
    WITHOUT_EXPORTS.lock().iter().any(|known| **known == *path)
}

/// The last build of a path counts.
pub(crate) fn note(c: &LinkerContext, source_index: u32) {
    let path = &c.parse_graph().input_files.items_source()[source_index as usize].path;
    let mut known = WITHOUT_EXPORTS.lock();
    known.retain(|other| **other != *path.text);
    if path.is_file() && hands_out_nothing(c, source_index) {
        known.push(path.text.into());
    }
}

/// The bundle ends in `export default require_entry()`, which gives the `exports` of the wrapper. The function in the wrapper gets
/// them and `module` as its arguments, and `this` at the top level was made `exports` by the parser. Another file gets them
/// by an import of the entry point. Nobody else does before `bun:main` looks at them: the export has no value while the
/// module runs, and `bun:main` goes on without a pause unless a module of the bundle waits at its top level.
///
/// False in any doubt.
fn hands_out_nothing(c: &LinkerContext, source_index: u32) -> bool {
    let entry = source_index as usize;
    let ast = c.graph.ast.get(entry);
    let is_wrapped = c.options.output_format == OutputFormat::Esm
        && c.graph.meta.items_flags()[entry].wrap == crate::WrapKind::Cjs;
    let is_named = |symbol: &symbol::Symbol| {
        symbol.kind == symbol::Kind::Unbound && symbol.original_name == b"arguments"
    };
    is_wrapped
        && ast.flags.is_empty()
        && c.options.banner.is_empty()
        && c.options.footer.is_empty()
        && !ast.module_scope.contains_direct_eval
        && !ast.symbols.iter().any(is_named)
        && (c.graph.ast.items_top_level_await_keyword().iter()).all(|keyword| keyword.is_empty())
        && !(c.graph.ast.items_import_records().iter())
            .flat_map(|records| records.iter())
            .any(|record| record.source_index.is_valid() && record.source_index.get() == source_index)
}

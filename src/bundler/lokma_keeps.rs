//! Bun refuses to write an executable over a file of its program only where it compiles ahead of time. Lokma builds `--aot`
//! without that compiler, so the bundler of the command line asks here, from `check_overwritten_inputs` in
//! `linker_context/generateChunksInParallel.rs`. The entry points are compared by `check_entry_points_are_kept`.

use std::sync::OnceLock;

use crate::mal_prelude::*;
use crate::{EntryPoint, LinkerContext};

static OUTFILE: OnceLock<Box<[u8]>> = OnceLock::new();

/// The build writes an executable to `outfile`, a path as it was written on the command line.
pub fn keep_sources_from(outfile: &[u8]) {
    let _ = OUTFILE.set(Box::from(outfile));
}

/// Logs the reason if the executable would replace a file that the program was read from.
pub(crate) fn check(c: &LinkerContext, log: &bun_ast::Log) -> crate::Result<()> {
    let Some(outfile) = OUTFILE.get() else {
        return Ok(());
    };
    let target = bun_paths::Path::resolve(&[bun_core::top_level_dir(), outfile]);
    let sources = c.parse_graph().input_files.items_source();
    let kinds = c.graph.files.items_entry_point_kind();
    let is_replaced = c.graph.reachable_files.iter().any(|index| {
        let index = index.get() as usize;
        let path = &sources[index].path;
        path.is_file()
            && kinds[index] != EntryPoint::Kind::UserSpecified
            && crate::overwrite::is_same_file(&target, path.text)
    });
    if !is_replaced {
        return Ok(());
    }
    log.add_error_fmt(
        None,
        bun_ast::Loc::EMPTY,
        format_args!(
            "the executable would overwrite {}, which is part of the program. Choose another path with --outfile",
            bstr::BStr::new(outfile),
        ),
    );
    Err(crate::Error::BuildFailed)
}

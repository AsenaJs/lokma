//! Bun refuses to write an executable over a file of its program only where it compiles ahead of time. Lokma builds `--aot`
//! without that compiler. The bundler of the command line notes the files of the program here, from
//! `linker_context/generateChunksInParallel.rs`, and `build_command.rs` compares them once the path of the executable is
//! final. The entry points are compared by `check_entry_points_are_kept`.

use core::sync::atomic::{AtomicBool, Ordering};
use std::collections::BTreeMap;
use std::sync::{Mutex, PoisonError};

use crate::LinkerContext;
use crate::mal_prelude::*;

static KEEPS_SOURCES: AtomicBool = AtomicBool::new(false);
/// For each first entry point the files of the last build that began with it: one build is not compared with the files of
/// another program.
static SOURCES: Mutex<BTreeMap<Box<[u8]>, Vec<Box<[u8]>>>> = Mutex::new(BTreeMap::new());

/// The build of this process must not write its executable over a file of the program.
pub fn keep_sources() {
    KEEPS_SOURCES.store(true, Ordering::Relaxed);
}

/// Whether this is a build that `keep_sources` was called for.
pub(crate) fn keeps_sources() -> bool {
    KEEPS_SOURCES.load(Ordering::Relaxed)
}

/// Notes every file that the program was read from, if a build of this process keeps them.
pub(crate) fn note_sources(c: &LinkerContext) {
    if !KEEPS_SOURCES.load(Ordering::Relaxed) || !c.options.compile_mode.is_executable() {
        return;
    }
    let sources = c.parse_graph().input_files.items_source();
    let reachable = c.graph.reachable_files.iter();
    let paths = reachable.map(|index| &sources[index.get() as usize].path);
    let first = c.parse_graph().entry_points.first();
    let Some(entry) = first.and_then(|index| sources.get(index.get() as usize)) else {
        return;
    };
    let files = paths.filter(|path| path.is_file());
    let mut noted = SOURCES.lock().unwrap_or_else(PoisonError::into_inner);
    let files = files.map(|path| Box::from(path.text)).collect();
    noted.insert(Box::from(entry.path.text), files);
}

/// Whether an executable at `outfile` would replace a file that `note_sources` noted for the build whose entry points were
/// read from `entry_points`. A symlink at `outfile` is replaced itself, and of a file with several hard links the others
/// stay, so the real paths are compared. With `--preserve-symlinks` a noted path can lead through a link.
pub fn is_source_replaced<'a>(
    outfile: &[u8],
    entry_points: impl Iterator<Item = &'a [u8]>,
) -> bool {
    let sources = SOURCES.lock().unwrap_or_else(PoisonError::into_inner);
    let is_regular_file = bun_sys::lstat(&bun_paths::Path::from(outfile))
        .is_ok_and(|stat| bun_sys::S::ISREG(stat.st_mode as _));
    if !is_regular_file {
        return false;
    }
    let Some(replaced) = real_path(outfile) else {
        return false;
    };
    let mut own = entry_points.filter_map(|entry| sources.get(entry)).flatten();
    own.any(|source| {
        crate::overwrite::is_same_file(source, &replaced)
            && real_path(source).as_deref() == Some(&*replaced)
    })
}

fn real_path(path: &[u8]) -> Option<Vec<u8>> {
    let mut buffer = bun_paths::path_buffer_pool::get();
    let found = bun_sys::realpath(&bun_paths::Path::from(path), &mut buffer).ok()?;
    Some(found.to_vec())
}

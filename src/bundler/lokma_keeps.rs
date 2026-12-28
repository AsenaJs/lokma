//! Bun refuses to write an executable over a file of its program only where it compiles ahead of time. Lokma builds `--aot`
//! without that compiler. The bundler of the command line notes the files of the program here, from
//! `linker_context/generateChunksInParallel.rs`, and `build_command.rs` compares them once the path of the executable is
//! final. The entry points are compared by `check_entry_points_are_kept`. A `Bun.build` shares no list with other builds:
//! its files are read from the graph of the build itself, with `files_of`.

use core::sync::atomic::{AtomicBool, Ordering};
use std::sync::OnceLock;

use crate::LinkerContext;
use crate::mal_prelude::*;

static KEEPS_SOURCES: AtomicBool = AtomicBool::new(false);
static TELLS_FORKS: AtomicBool = AtomicBool::new(false);
static SOURCES: OnceLock<Vec<Box<[u8]>>> = OnceLock::new();

/// The build of this process must not write its executable over a file of the program.
pub fn keep_sources() {
    KEEPS_SOURCES.store(true, Ordering::Relaxed);
}

/// The build of this process was asked for with `--aot`: it says which modules can `fork()`.
pub fn tell_forks() {
    TELLS_FORKS.store(true, Ordering::Relaxed);
}

/// A file that only a `fork()` names is not in the executable. Its path is not read from the program: each module that
/// imports `child_process` and writes `fork(`, or imports `cluster` and writes `setupPrimary(`, is named once.
fn say_modules_that_fork(c: &LinkerContext) {
    let sources = c.parse_graph().input_files.items_source();
    let records = c.graph.ast.items_import_records();
    let reachable = c.graph.reachable_files.iter();
    for index in reachable.map(|index| index.get() as usize) {
        let source = &sources[index];
        let imports = |module: &[u8]| {
            records[index].as_slice().iter().any(|record| {
                let name = record.path.text;
                name.strip_prefix(b"node:").unwrap_or(name) == module
            })
        };
        let writes = |call: &[u8]| {
            let mut windows = source.contents.windows(call.len());
            windows.any(|window| window == call)
        };
        let forks = imports(b"child_process") && (writes(b"fork(") || writes(b"fork as "));
        let sets_up = imports(b"cluster") && (writes(b"setupPrimary(") || writes(b"setupMaster("));
        let call = match (forks, sets_up) {
            (true, _) => "fork()",
            (_, true) => "cluster.setupPrimary()",
            _ => continue,
        };
        let module = bun_paths::Path::relative(bun_core::top_level_dir(), source.path.text).to_vec();
        bun_core::note!(
            "{} calls {}: a file that only this call names is not in the executable. Give it to the build as another entry point",
            bstr::BStr::new(&module),
            call,
        );
    }
}

/// Notes every file that the program was read from, if the build keeps them.
pub(crate) fn note_sources(c: &LinkerContext) {
    if !KEEPS_SOURCES.load(Ordering::Relaxed) || !c.options.compile_mode.is_executable() {
        return;
    }
    if TELLS_FORKS.load(Ordering::Relaxed) {
        say_modules_that_fork(c);
    }
    let sources = c.parse_graph().input_files.items_source();
    let reachable = c.graph.reachable_files.iter();
    let paths = reachable.map(|index| &sources[index.get() as usize].path);
    let files = paths.filter(|path| path.is_file());
    let _ = SOURCES.set(files.map(|path| Box::from(path.text)).collect());
}

/// Whether the program asks for a module that the build did not find again when it runs. An executable that Bun compiles
/// ahead of time does, so its error has the `code` that programs look at.
pub(crate) fn looks_for_missing_modules(c: &LinkerContext) -> bool {
    KEEPS_SOURCES.load(Ordering::Relaxed) && c.options.compile_mode.is_executable()
}

/// The files that the modules and embedded files of `bundle` were read from.
pub fn files_of(bundle: &crate::BundleV2<'_>) -> Vec<Box<[u8]>> {
    let sources = bundle.graph.input_files.items_source().iter();
    let files = sources
        .map(|source| &source.path)
        .filter(|path| path.is_file());
    files.map(|path| Box::from(path.text)).collect()
}

/// Whether an executable at `outfile` would replace a file that `note_sources` noted.
pub fn is_source_replaced(outfile: &[u8]) -> bool {
    let sources = SOURCES.get().map_or(&[][..], Vec::as_slice);
    is_one_of(outfile, sources.iter().map(|source| &**source))
}

/// Whether an executable at `outfile` would replace one of the files in `sources`. A symlink at `outfile` is replaced
/// itself, and of a file with several hard links the others stay, so the real paths are compared. With
/// `--preserve-symlinks` a path of a source can lead through a link.
pub fn is_one_of<'a>(outfile: &[u8], mut sources: impl Iterator<Item = &'a [u8]>) -> bool {
    let is_regular_file = bun_sys::lstat(&bun_paths::Path::from(outfile))
        .is_ok_and(|stat| bun_sys::S::ISREG(stat.st_mode as _));
    if !is_regular_file {
        return false;
    }
    let Some(replaced) = real_path(outfile) else {
        return false;
    };
    sources.any(|source| {
        crate::overwrite::is_same_file(source, &replaced)
            && real_path(source).as_deref() == Some(&*replaced)
    })
}

/// Whether an executable at `outfile` would replace one of `assets`, or a file below one that is a folder.
pub fn is_at_or_below_one_of<'a>(
    outfile: &[u8],
    mut assets: impl Iterator<Item = &'a [u8]>,
) -> bool {
    let is_regular_file = bun_sys::lstat(&bun_paths::Path::from(outfile))
        .is_ok_and(|stat| bun_sys::S::ISREG(stat.st_mode as _));
    let Some(replaced) = real_path(outfile).filter(|_| is_regular_file) else {
        return false;
    };
    assets.any(|asset| {
        let rest = real_path(asset)
            .and_then(|asset| replaced.strip_prefix(asset.as_slice()).map(<[u8]>::to_vec));
        rest.is_some_and(|rest| rest.first().is_none_or(|&byte| byte == bun_paths::SEP))
    })
}

fn real_path(path: &[u8]) -> Option<Vec<u8>> {
    let mut buffer = bun_paths::path_buffer_pool::get();
    let found = bun_sys::realpath(&bun_paths::Path::from(path), &mut buffer).ok()?;
    Some(found.to_vec())
}

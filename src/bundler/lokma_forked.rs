//! `fork()` in an executable that was built with `--aot` runs only what the build has put into it. Bun's ahead-of-time
//! compiler finds the files that a program names there. Lokma has none, so it reads the text of the modules that are
//! outside of `node_modules`, import `child_process` or `cluster` and say `fork`: `lokma_forks` says which path each call
//! names, and a path that leads to a file of code makes that file an entry point.

use core::sync::atomic::{AtomicBool, Ordering};

use bun_core::strings;

use crate::bundle_v2::BundleV2;
use crate::bundle_v2::bv2_impl::EntryPointModule;
use crate::mal_prelude::*;

const EXTENSIONS: [&[u8]; 8] = [
    b".js", b".mjs", b".cjs", b".ts", b".mts", b".cts", b".jsx", b".tsx",
];

/// How many of the files that were brought in the line of the build names.
const NAMES_SHOWN: usize = 10;

static IS_ASKED: AtomicBool = AtomicBool::new(false);

/// The build of this process was asked for with `--aot`: what its modules `fork()` is compiled in.
pub fn compile_forked_files() {
    IS_ASKED.store(true, Ordering::Relaxed);
}

fn is_in_packages(path: &[u8]) -> bool {
    path.split(|&byte| byte == b'/')
        .any(|folder| folder == b"node_modules")
}

/// Says which files are in the executable only because a module may `fork()` them.
fn say(mut files: Vec<Vec<u8>>) {
    if files.is_empty() {
        return;
    }
    files.sort_unstable();
    let shown = files.iter().take(NAMES_SHOWN).map(|file| {
        let path = bun_paths::Path::relative(bun_core::top_level_dir(), file).to_vec();
        match path.starts_with(b"../") {
            true => path,
            false => [b"./".as_slice(), &path].concat(),
        }
    });
    let names = shown.collect::<Vec<_>>().join(b", ".as_slice());
    let names = bstr::BStr::new(&names);
    match files.len().saturating_sub(NAMES_SHOWN) {
        0 => bun_core::Output::println(format_args!("fork: compiled in {names}")),
        more => {
            bun_core::Output::println(format_args!("fork: compiled in {names} and {more} more"))
        }
    }
}

fn is_file(path: &[u8]) -> bool {
    bun_sys::stat(&bun_paths::Path::from(path))
        .is_ok_and(|stat| bun_sys::S::ISREG(stat.st_mode as _))
}

/// The files that the calls in the module at `path` name. One that a call starts in a folder is looked for there, and
/// beside the module if that folder has none.
fn named_by(path: &[u8], text: &[u8], files: &mut Vec<Vec<u8>>) {
    let Some(directory) = bun_paths::dirname(path) else {
        return;
    };
    for lokma_forks::Named { path: name, folder } in lokma_forks::forked(text) {
        if !EXTENSIONS.iter().any(|extension| name.ends_with(extension)) {
            continue;
        }
        let below = folder
            .map(|folder| bun_paths::Path::resolve(&[directory, &folder, &name]).to_vec())
            .filter(|file| is_file(file));
        let file = below.unwrap_or_else(|| bun_paths::Path::resolve(&[directory, &name]).to_vec());
        if !files.contains(&file) && is_file(&file) {
            files.push(file);
        }
    }
}

/// The files of code that the modules of `bundle` may `fork()`, whether the build has them already or not.
fn named_files(bundle: &BundleV2<'_>) -> Vec<Vec<u8>> {
    let mut files = Vec::new();
    if !IS_ASKED.load(Ordering::Relaxed) || !bundle.transpiler.options.compile_mode.is_executable()
    {
        return files;
    }
    let sources = bundle.graph.input_files.items_source();
    let records = bundle.graph.ast.items_import_records();
    for (source, imports) in sources.iter().zip(records) {
        let path: &[u8] = source.path.text;
        let starts_processes = imports.as_slice().iter().any(|record| {
            let name: &[u8] = record.path.text;
            matches!(
                name.strip_prefix(b"node:").unwrap_or(name),
                b"child_process" | b"cluster"
            )
        });
        if starts_processes
            && source.path.is_file()
            && !is_in_packages(path)
            && strings::contains(source.contents(), b"fork")
        {
            named_by(path, source.contents(), &mut files);
        }
    }
    files
}

impl BundleV2<'_> {
    /// Makes entry points of the files that the modules of this build may `fork()`, until a round finds no new one.
    pub(crate) fn enqueue_forked_files(&mut self) -> Result<(), crate::Error> {
        let mut brought = Vec::new();
        loop {
            let before = brought.len();
            for file in named_files(self) {
                match self.enqueue_unmatched_entry_point(&file)? {
                    EntryPointModule::New => brought.push(file),
                    EntryPointModule::Existing(index) if !self.is_an_entry_point(index) => {
                        let slot = self.graph.entry_points.len() as u32;
                        self.set_existing_entry_point(slot, index);
                        brought.push(file);
                    }
                    EntryPointModule::Existing(_) | EntryPointModule::None => {}
                }
            }
            if brought.len() == before {
                say(brought);
                return Ok(());
            }
            self.wait_for_parse();
        }
    }

    fn is_an_entry_point(&self, index: u32) -> bool {
        self.graph.entry_points.iter().any(|it| it.get() == index)
    }
}

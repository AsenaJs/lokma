//! `fork()` in an executable that was built with `--aot` runs only what the build has put into it. Bun's ahead-of-time
//! compiler finds the files that a program names there. Lokma has none, so it reads the text of the modules that are
//! outside of `node_modules` and import `child_process` or `cluster`: `lokma_forks` says which path each call names, and
//! where a file of code is looked for under it. That file becomes an entry point.

use core::sync::atomic::{AtomicBool, Ordering};

use crate::bundle_v2::BundleV2;
use crate::bundle_v2::bv2_impl::EntryPointModule;
use crate::mal_prelude::*;

/// How many of the files that were brought in the line of the build names.
const NAMES_SHOWN: usize = 10;

static IS_ASKED: AtomicBool = AtomicBool::new(false);

/// A file that is in the build because a module may `fork()` it.
struct Forked {
    file: Vec<u8>,
    module: Vec<u8>,
}

/// The build of this process was asked for with `--aot`: what its modules `fork()` is compiled in.
pub fn compile_forked_files() {
    IS_ASKED.store(true, Ordering::Relaxed);
}

fn is_in_packages(path: &[u8]) -> bool {
    path.split(|&byte| byte == b'/')
        .any(|folder| folder == b"node_modules")
}

/// The path as a line of the build shows it.
fn shown(file: &[u8]) -> Vec<u8> {
    let path = bun_paths::Path::relative(bun_core::top_level_dir(), file).to_vec();
    match path.starts_with(b"../") {
        true => path,
        false => [b"./".as_slice(), &path].concat(),
    }
}

/// Says which files are in the executable only because a module may `fork()` them.
fn say(mut files: Vec<Vec<u8>>) {
    if files.is_empty() {
        return;
    }
    files.sort_unstable();
    let names = files.iter().take(NAMES_SHOWN).map(|file| shown(file));
    let names = names.collect::<Vec<_>>().join(b", ".as_slice());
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

/// The files that the calls in the module at `path` name.
fn named_by(path: &[u8], text: &[u8], files: &mut Vec<Forked>) {
    let Some(directory) = bun_paths::dirname(path) else {
        return;
    };
    for named in lokma_forks::forked(text) {
        let found = named.places().into_iter().find_map(|(folder, name)| {
            let file = match folder {
                Some(folder) => bun_paths::Path::resolve(&[directory, folder, &name]).to_vec(),
                None => bun_paths::Path::resolve(&[directory, &name]).to_vec(),
            };
            is_file(&file).then_some(file)
        });
        if let Some(file) = found
            && !files.iter().any(|it| it.file == file)
        {
            let module = path.to_vec();
            files.push(Forked { file, module });
        }
    }
}

/// The files of code that the modules of `bundle` may `fork()`, whether the build has them already or not.
fn named_files(bundle: &BundleV2<'_>) -> Vec<Forked> {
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
        if starts_processes && source.path.is_file() && !is_in_packages(path) {
            named_by(path, source.contents(), &mut files);
        }
    }
    files
}

impl BundleV2<'_> {
    /// Makes entry points of the files that the modules of this build may `fork()`, until a round finds no new one.
    pub(crate) fn enqueue_forked_files(&mut self) -> Result<(), crate::Error> {
        let mut brought: Vec<(Forked, u32)> = Vec::new();
        loop {
            let before = brought.len();
            for forked in named_files(self) {
                match self.enqueue_unmatched_entry_point(&forked.file)? {
                    EntryPointModule::New => {
                        if let Some(entry) = self.graph.entry_points.last() {
                            brought.push((forked, entry.get()));
                        }
                    }
                    EntryPointModule::Existing(index) if !self.is_an_entry_point(index) => {
                        let slot = self.graph.entry_points.len() as u32;
                        self.set_existing_entry_point(slot, index);
                        brought.push((forked, index));
                    }
                    EntryPointModule::Existing(_) | EntryPointModule::None => {}
                }
            }
            if brought.len() == before {
                break;
            }
            self.wait_for_parse();
        }
        self.say_why_failed_files_are_built(&brought);
        say(brought.into_iter().map(|(forked, _)| forked.file).collect());
        Ok(())
    }

    fn is_an_entry_point(&self, index: u32) -> bool {
        self.graph.entry_points.iter().any(|it| it.get() == index)
    }

    /// Which modules `roots` bring into the build, themselves included.
    fn modules_from(&self, roots: impl Iterator<Item = u32>) -> Vec<bool> {
        let records = self.graph.ast.items_import_records();
        let mut is_reached = vec![false; records.len()];
        let mut waiting: Vec<u32> = roots.collect();
        while let Some(index) = waiting.pop() {
            let index = index as usize;
            if index >= records.len() || is_reached[index] {
                continue;
            }
            is_reached[index] = true;
            let imported = records[index].as_slice().iter();
            waiting.extend(imported.map(|record| record.source_index.get()));
        }
        is_reached
    }

    /// An error in a file that only a `fork()` has brought into the build does not show why the build read it: one more
    /// line says so.
    fn say_why_failed_files_are_built(&self, brought: &[(Forked, u32)]) {
        let log = self.transpiler.log();
        if brought.is_empty() || !log.has_errors() {
            return;
        }
        let failed: Vec<Box<[u8]>> = log.msgs.with_taken(|messages| {
            let errors = messages
                .iter()
                .filter(|message| message.kind == bun_ast::Kind::Err);
            let places = errors.filter_map(|message| message.data.location.as_ref());
            places.map(|location| location.file.clone()).collect()
        });
        let is_brought = |index: u32| brought.iter().any(|(_, it)| *it == index);
        let listed = self.graph.entry_points.iter().map(|it| it.get());
        let listed = self.modules_from(listed.filter(|&index| !is_brought(index)));
        let sources = self.graph.input_files.items_source();
        for (forked, index) in brought {
            let reached = self.modules_from(core::iter::once(*index));
            let has_failed = sources.iter().enumerate().any(|(at, source)| {
                reached.get(at) == Some(&true)
                    && listed.get(at) != Some(&true)
                    && failed
                        .iter()
                        .any(|file| **file == *source.path.text || **file == *source.path.pretty)
            });
            if has_failed {
                log.add_error_fmt(
                    None,
                    bun_ast::Loc::EMPTY,
                    format_args!(
                        "{} is compiled in because {} forks it",
                        bstr::BStr::new(&shown(&forked.file)),
                        bstr::BStr::new(&shown(&forked.module)),
                    ),
                );
            }
        }
    }
}

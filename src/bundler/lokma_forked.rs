//! `fork()` in an executable that was built with `--aot` runs only what the build has put into it. Bun's ahead-of-time
//! compiler finds the files that a program names there. Lokma has none, so it reads the text: in a module outside of
//! `node_modules` that imports `child_process` or `cluster` and says `fork`, a string that names a file of code next to
//! the module, or in a folder that another of its strings names, makes that file an entry point.

use bun_core::strings;

use crate::mal_prelude::*;

const EXTENSIONS: [&[u8]; 8] = [
    b".js", b".mjs", b".cjs", b".ts", b".mts", b".cts", b".jsx", b".tsx",
];

const LONGEST_NAME: usize = 256;

/// What stands between a quote and the next one of its kind on the same line. Spans overlap: what is no name of a file
/// or folder is dropped by looking for it.
fn quoted(text: &[u8]) -> impl Iterator<Item = &[u8]> {
    text.iter().enumerate().filter_map(move |(at, &quote)| {
        if !matches!(quote, b'"' | b'\'' | b'`') {
            return None;
        }
        let rest = &text[at + 1..];
        let line = &rest[..rest.len().min(LONGEST_NAME)];
        let end = line.iter().position(|&byte| byte == quote || byte == b'\n')?;
        let found = &line[..end];
        (line[end] == quote && !found.is_empty() && !found.contains(&0)).then_some(found)
    })
}

fn is_kind(path: &[u8], is_wanted: fn(u32) -> bool) -> bool {
    bun_sys::stat(&bun_paths::Path::from(path))
        .is_ok_and(|stat| is_wanted(stat.st_mode as u32))
}

fn is_code_file(path: &[u8]) -> bool {
    is_kind(path, |mode| bun_sys::S::ISREG(mode as _))
}

fn is_folder(path: &[u8]) -> bool {
    is_kind(path, |mode| bun_sys::S::ISDIR(mode as _))
}

fn named_by(path: &[u8], text: &[u8], files: &mut Vec<Vec<u8>>) {
    let Some(directory) = bun_paths::dirname(path) else {
        return;
    };
    let mut names = Vec::new();
    let mut folders: Vec<&[u8]> = vec![b"."];
    for found in quoted(text) {
        if EXTENSIONS.iter().any(|extension| found.ends_with(extension)) {
            names.push(found);
        } else if !folders.contains(&found)
            && is_folder(&bun_paths::Path::resolve(&[directory, found]))
        {
            folders.push(found);
        }
    }
    for name in names {
        for folder in &folders {
            let file = bun_paths::Path::resolve(&[directory, *folder, name]).to_vec();
            if !files.contains(&file) && is_code_file(&file) {
                files.push(file);
            }
        }
    }
}

/// The files of code that the modules of `bundle` may `fork()`, whether the build has them already or not.
pub(crate) fn named_files(bundle: &crate::BundleV2<'_>) -> Vec<Vec<u8>> {
    let mut files = Vec::new();
    if !crate::lokma_keeps::keeps_sources() || !bundle.transpiler.options.compile_mode.is_executable() {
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
            && !strings::contains(path, b"node_modules")
            && strings::contains(source.contents(), b"fork")
        {
            named_by(path, source.contents(), &mut files);
        }
    }
    files
}

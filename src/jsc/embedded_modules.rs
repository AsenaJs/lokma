//! Finds modules for an executable that has no resolver: one that was cut to its program (`src/lokma/cut`), which does not
//! ask for one.
//!
//! What such a program runs lies in its executable by name. On disk only a whole name is found, as an add-on has it. What
//! would take the search of `bun run`, an extension or a package, is refused with an error that says how to keep it.

use core::cell::OnceCell;
use core::ffi::{CStr, c_char};

use bun_core::{Utf8Bytes, strings};
use bun_options_types::standalone_path::is_bun_standalone_file_path;
use bun_paths::Path;
use bun_removable_features::{Feature, RemovableFeatureState};
use bun_resolver::StandaloneModuleGraph as _;
use bun_resolver::fs::{FileSystem, PathName};
use bun_sys::{ExistsAtType, Fd};

use crate::resolver_jsc::path_without_query;
use crate::uuid::UUID;
use crate::virtual_machine::{ResolveMode, VirtualMachine, runtime_hooks};
use crate::web_worker::Unresolved;
use crate::zig_stack_trace::{SOURCE_LINES_COUNT, ZigStackTrace};
use crate::{JSGlobalObject, JSValue, ResolveMessage};

/// Specifiers that name a module by themselves. The loader reads them, or says what is wrong with them.
const WHOLE_NAMES: [&[u8]; 5] = [b"data:", b"macro:", b"http://", b"https://", b"//"];

/// What the resolver tries behind a name.
const EXTENSIONS: [&[u8]; 9] = [
    b".tsx", b".jsx", b".ts", b".mjs", b".js", b".cjs", b".cts", b".mts", b".json",
];

/// What `specifier` leads to from the module or, unless `is_a_file_path`, the folder `source`, with the query of the
/// specifier in `query_string`. `None`: the executable has the resolver, or it leads to something on disk that only the
/// resolver finds.
pub(crate) fn resolve(
    global: &JSGlobalObject,
    specifier: &[u8],
    source: &[u8],
    query_string: Option<&mut bun_core::String>,
    mode: ResolveMode,
    is_a_file_path: bool,
) -> Option<Result<bun_core::String, JSValue>> {
    if !bun_removable_features::is_removed(Feature::FileResolution) {
        return None;
    }
    let name_of = |path: &[u8]| Some(Ok(bun_core::String::clone_utf8(path)));
    let not_found = || {
        let kind = mode.import_kind();
        let error = ResolveMessage::create_module_not_found(global, specifier, source, kind);
        Some(Err(error))
    };
    if WHOLE_NAMES.iter().any(|it| specifier.starts_with(it)) {
        return name_of(specifier);
    }
    if let Some(id) = specifier.strip_prefix(b"blob:") {
        return match (runtime_hooks().has_blob_url)(id) {
            true => name_of(specifier),
            false => not_found(),
        };
    }

    let query = strings::index_of_char_usize(specifier, b'?').unwrap_or(specifier.len());
    let (name, query) = specifier.split_at(query);
    let importer = source.strip_prefix(b"file://").unwrap_or(source);
    let folder = match is_a_file_path {
        true => PathName::init(path_without_query(importer)).dir_with_trailing_slash(),
        false => importer,
    };
    match find(global.bun_vm(), folder, name, mode) {
        Found::At(path) => {
            if let Some(query_string) = query_string {
                *query_string = bun_core::String::clone_utf8(query);
            }
            name_of(&path)
        }
        Found::Nothing => not_found(),
        Found::ByResolver => None,
    }
}

/// What `require.resolve(specifier, { paths })` gives: [`resolve`] from each folder of `paths`, one after the other.
pub fn resolve_from_folders(
    global: &JSGlobalObject,
    specifier: &bun_core::String,
    source: &bun_core::String,
    paths: &[bun_core::String],
    mode: ResolveMode,
) -> Option<Result<bun_core::String, JSValue>> {
    let (specifier, source) = (specifier.to_utf8(), source.to_utf8());
    for path in paths {
        let path = path.to_utf8();
        let folder = Path::resolve(&[FileSystem::get().top_level_dir(), path.slice()]);
        match resolve(global, specifier.slice(), &folder, None, mode, false) {
            Some(Err(_)) => {}
            found => return found,
        }
    }
    let kind = mode.import_kind();
    let error = ResolveMessage::create_module_not_found(global, specifier.slice(), source.slice(), kind);
    Some(Err(error))
}

enum Found {
    At(Vec<u8>),
    Nothing,
    ByResolver,
}

fn find(vm: &VirtualMachine, folder: &[u8], name: &[u8], mode: ResolveMode) -> Found {
    if name.is_empty() || strings::contains_char(name, 0) {
        return Found::Nothing;
    }
    let name = &*bun_resolver::path_of_specifier(name, mode.import_kind());
    if let Some(graph) = vm.standalone_module_graph
        && let Some(embedded) = graph.resolve(folder, name)
    {
        return Found::At(embedded.to_vec());
    }
    if is_bun_standalone_file_path(name) {
        return Found::Nothing;
    }
    let is_on_disk = bun_paths::is_absolute(folder) && !is_bun_standalone_file_path(folder);
    let folder = match is_on_disk {
        true => folder,
        false => FileSystem::get().top_level_dir(),
    };
    if bun_resolver::is_package_path(name) {
        return match is_installed(folder, name) {
            true => Found::ByResolver,
            false => Found::Nothing,
        };
    }
    find_on_disk(folder, name)
}

/// Without the links on the way to it, as the resolver gives it: unless `NODE_PRESERVE_SYMLINKS` is `1`.
fn real_path_of(path: &bun_core::ZStr) -> Vec<u8> {
    let env = VirtualMachine::get().env_loader();
    if env.get(b"NODE_PRESERVE_SYMLINKS") == Some(b"1") {
        return path.as_bytes().to_vec();
    }
    let mut buffer = bun_paths::path_buffer_pool::get();
    match bun_sys::realpath(path, &mut buffer) {
        Ok(real) => real.to_vec(),
        Err(_) => path.as_bytes().to_vec(),
    }
}

/// A file under its whole name. A folder, or a file with one of [`EXTENSIONS`], is left to the resolver.
fn find_on_disk(folder: &[u8], name: &[u8]) -> Found {
    let mut path = Path::resolve(&[folder, name]);
    match kind_of(&path) {
        Some(ExistsAtType::File) if !bun_paths::has_trailing_sep(name) => {
            return Found::At(real_path_of(&path));
        }
        Some(ExistsAtType::Directory) if !can_be_a_module(&path) => {}
        Some(_) => return Found::ByResolver,
        None => {}
    }
    let length = path.len();
    for extension in EXTENSIONS {
        path.truncate(length);
        path.extend_from_slice(extension);
        if kind_of(&path).is_some() {
            return Found::ByResolver;
        }
    }
    Found::Nothing
}

/// Whether the folder at `path` has something that the resolver would take for it.
fn can_be_a_module(path: &bun_core::ZStr) -> bool {
    let has = |name: &[u8]| kind_of(&Path::resolve(&[path.as_bytes(), name])).is_some();
    has(b"package.json") || EXTENSIONS.iter().any(|extension| has(&[b"index", *extension].concat()))
}

/// Whether a `node_modules` at or above `folder` has the package of `specifier`.
fn is_installed(folder: &[u8], specifier: &[u8]) -> bool {
    let slash_from = |from| bun_core::strings::index_of_char_pos(specifier, b'/', from);
    let mut slash = slash_from(0);
    if specifier.starts_with(b"@") {
        slash = slash.and_then(|at| slash_from(at + 1));
    }
    let end = slash.unwrap_or(specifier.len());
    bun_paths::ancestors(folder).any(|ancestor| {
        let package = Path::resolve(&[ancestor, b"node_modules", &specifier[..end]]);
        kind_of(&package).is_some()
    })
}

fn kind_of(path: &bun_core::ZStr) -> Option<ExistsAtType> {
    bun_sys::exists_at_type(Fd::cwd(), path).ok()
}

/// The text of the module of the executable at `path`, for the source line that a printed error shows.
pub(crate) fn text_of(vm: &VirtualMachine, path: &bun_core::String) -> Utf8Bytes<'static> {
    let path = path.to_utf8();
    let graph = vm.standalone_module_graph;
    match graph.and_then(|graph| graph.find(path.slice())) {
        Some(file) => file.to_wtf_string().into_utf8(),
        None => Utf8Bytes::EMPTY,
    }
}

/// The engine has no text of a module that is in the executable, so the lines that a printed error shows above itself
/// are read from there. Frames that a source map in the executable answers for do not come here.
pub(crate) fn show_lines_of_module<'a>(
    vm: &VirtualMachine,
    stack: &mut ZigStackTrace<'a>,
    top: usize,
    source_code: &'a mut Utf8Bytes<'static>,
) {
    let Some(frame) = stack.frames().get(top) else {
        return;
    };
    let line = frame.position.line.zero_based();
    if stack.source_lines_numbers[0] != -1
        || line < 0
        || !is_bun_standalone_file_path(frame.source_url.to_utf8().slice())
    {
        return;
    }
    *source_code = text_of(vm, &frame.source_url);
    let code: &'a [u8] = source_code.slice();
    if let Some(lines) =
        bun_core::strings::get_lines_in_text::<SOURCE_LINES_COUNT>(code, line as u32)
    {
        stack.set_source_lines(&lines, line);
    }
}

/// The file that `Bun.cron` is to run, from the folder of the file that asks for it.
pub fn find_script(folder: &[u8], name: &[u8]) -> Option<Vec<u8>> {
    let base = FileSystem::get().top_level_dir();
    match find_on_disk(&Path::resolve(&[base, folder]), name) {
        Found::At(path) => Some(path),
        _ => None,
    }
}

/// What a Worker of `parent` starts with that no module of the executable answers for as it is written. A name behind
/// `blob:` that is too short for a UUID is the name of a file.
pub(crate) fn find_entry_point_of_worker<'s>(
    parent: &VirtualMachine,
    specifier: &'s [u8],
    path_on_disk: &'s OnceCell<Vec<u8>>,
) -> Result<&'s [u8], Unresolved> {
    if let Some(graph) = parent.standalone_module_graph
        && let std::borrow::Cow::Owned(converted) = bun_paths::from_portable(specifier)
        && let Some(file) = graph.resolve(graph.base_public_path_with_default_suffix(), &converted)
    {
        return Ok(file);
    }
    if let Some(id) = specifier.strip_prefix(b"blob:")
        && id.len() >= UUID::STRING_LENGTH
    {
        return match (runtime_hooks().has_blob_url)(id) {
            true => Ok(specifier),
            false => Err(Unresolved::Because("Blob URL is missing")),
        };
    }
    let entry_point = bstr::BStr::new(specifier);
    let hint = match find_on_disk(FileSystem::get().top_level_dir(), specifier) {
        Found::At(path) => return Ok(path_on_disk.get_or_init(|| path)),
        Found::Nothing => "",
        Found::ByResolver => {
            ". Something on disk could be meant: to look for it as bun run does, build with --keep=build:resolver"
        }
    };
    parent.log.add_error_fmt(
        None,
        bun_ast::Loc::EMPTY,
        format_args!("Could not find the entry point \"{entry_point}\"{hint}"),
    );
    Err(Unresolved::Logged)
}

unsafe extern "C" {
    /// `src/trim/removable_features/state.rs`. Nothing writes it after the executable is built.
    #[link_name = "Bun__removableFeatureState"]
    safe static FEATURES: RemovableFeatureState;
}

/// For the error about a feature that a cut left out: the value of `--keep` that brings it back, with the option that it
/// takes beside it, or an empty text if none does. Null for a feature that is there or that something else removed.
#[unsafe(no_mangle)]
extern "C" fn Lokma__valueThatKeeps(feature: u16) -> *const c_char {
    let mark = FEATURES.removal.get(usize::from(feature));
    if mark != Some(&RemovableFeatureState::LEFT_OUT_BY_CUT) {
        return core::ptr::null();
    }
    let value: &CStr = match Feature::from_index(feature) {
        Some(Feature::FileResolution) => c"build:resolver",
        Some(Feature::RuntimeTranspiler | Feature::DataFileLoaders) => c"build:transpiler",
        Some(Feature::Bundler) => c"Bun.build",
        Some(Feature::S3Client) => c"Bun.s3",
        Some(Feature::Http3 | Feature::FetchHttp3) => c"q:http3",
        Some(Feature::ServeHttp2) => c"q:http2",
        Some(Feature::Test) => c"bun:test --no-cut",
        _ => c"",
    };
    value.as_ptr()
}

/// For the error about a module of the disk: what a build has to say so that this executable would load it. Bit 1: the
/// parser is gone, `--keep=build:transpiler`. Bit 2: the executable runs only what was compiled into it,
/// `--aot-allow-code-from-disk`.
#[unsafe(no_mangle)]
extern "C" fn Lokma__whatCodeFromDiskNeeds() -> u8 {
    let has_no_parser = bun_removable_features::is_removed(Feature::RuntimeTranspiler);
    let runs_only_compiled_code = bun_standalone_graph::Graph::get_ref().is_some_and(|graph| {
        let flags = bun_standalone_graph::StandaloneModuleGraph::Flags::RUNS_ONLY_COMPILED_CODE;
        graph.flags.contains(flags)
    });
    u8::from(has_no_parser) | u8::from(runs_only_compiled_code) << 1
}

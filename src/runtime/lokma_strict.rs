//! `--disallow-code-generation-from-strings=strict` in a `bun build --compile` executable: the program is what the executable holds, and a file
//! on disk is no part of it. Data formats, style sheets, pages and files that are read as they are load from disk. What would run as a script,
//! or be made into one, does not. The stock Bun has this from its engine, which runs static code only.

use bun_ast::Loader;
use bun_jsc::{JSGlobalObject, JSValue};

unsafe extern "C" {
    safe fn Bun__createCodeGenerationFromStringsError(global: &JSGlobalObject) -> JSValue;
}

/// The error that loading the file at `path` with `loader` throws, if it is not to be loaded. `is_virtual` says that the text is not
/// that of a file, as with a plugin or a `data:` URL, which are refused where they are made into a module.
pub(crate) fn refusal_of_script_from_disk(global: &JSGlobalObject, loader: Loader, path: &[u8], is_virtual: bool) -> Option<JSValue> {
    let is_made_into_script = matches!(
        loader,
        Loader::Js | Loader::Jsx | Loader::Ts | Loader::Tsx | Loader::Text | Loader::Md | Loader::Bunsh | Loader::Wasm
    );
    if !is_made_into_script
        || is_virtual
        || bun_core::code_generation_from_strings_by_flags() != bun_core::CodeGenerationFromStrings::Strict
        || bun_standalone_graph::Graph::get_ref().is_none()
        || bun_options_types::standalone_path::is_bun_standalone_file_path(path)
    {
        return None;
    }
    Some(Bun__createCodeGenerationFromStringsError(global))
}

/// Whether the object URL `url` names a file on disk, as `URL.createObjectURL(Bun.file(path))` does: it loads as that file.
#[unsafe(no_mangle)]
extern "C" fn Bun__isObjectURLOfFile(url: &bun_core::String) -> bool {
    let url = url.to_utf8();
    let Some(id) = url.strip_prefix(b"blob:") else {
        return false;
    };
    let id = bun_core::strings::split(id, b"?").next().unwrap_or(id);
    crate::webcore::object_url_registry::ObjectURLRegistry::singleton()
        .resolve_and_dupe(id)
        .is_some_and(|blob| blob.needs_to_read_file())
}

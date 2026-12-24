//! JSON from disk in a program that was cut without its transpiler. `require(path)` of a file of settings loads data and no
//! code, so it is no part of the promise that `--sealed` makes. The engine parses the text.

use bun_jsc::resolved_source::Tag;
use bun_jsc::{ErrorableResolvedSource, ResolvedSource};

/// The module for the JSON file at the absolute path `specifier`. None for any other file and for one that cannot be read.
pub(crate) fn load(specifier: &bun_core::String) -> Option<ErrorableResolvedSource> {
    let path = specifier.to_utf8();
    let path = path.slice();
    if !path.starts_with(b"/") || !path.ends_with(b".json") {
        return None;
    }
    let text = bun_sys::File::read_from(bun_sys::Fd::cwd(), path).ok()?;
    let text = text.strip_prefix(b"\xEF\xBB\xBF").unwrap_or(&text);
    Some(ErrorableResolvedSource::ok(ResolvedSource {
        source_code: bun_core::String::clone_utf8(text),
        source_url: specifier.clone(),
        tag: Tag::JsonForObjectLoader,
        ..Default::default()
    }))
}

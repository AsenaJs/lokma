//! JSON, databases and WebAssembly from disk in a program that was cut without its transpiler. `require(path)` of a file of settings
//! loads data and no code, so it is no part of the promise that `--sealed` makes. The engine parses the text. For a database
//! it gets the text of ours that opens the file, as in a program with a transpiler.

use bun_ast::Loader;
use bun_bundler::options::ImportSuffix;
use bun_core::strings;
use bun_jsc::resolved_source::Tag;
use bun_jsc::{ErrorableResolvedSource, JSGlobalObject, ResolvedSource};

/// The module for the JSON file or the database at the absolute path `specifier`, with or without a query behind it. None for any other file,
/// for one that cannot be read, and if the program asks for something else than its data: `type` is what an import has in
/// `with`, `loader` what it is forced to, and `?raw` or `?url` counts where there is no `type`.
pub(crate) fn load(
    specifier: &bun_core::String,
    r#type: Option<&bun_core::String>,
    loader: Option<Loader>,
) -> Option<ErrorableResolvedSource> {
    let specifier_utf8 = specifier.to_utf8();
    let path = specifier_utf8.slice();
    let query = strings::index_of_char_usize(path, b'?').unwrap_or(path.len());
    let (path, query) = path.split_at(query);
    if !path.starts_with(b"/") {
        return None;
    }
    let loader = match (r#type, loader) {
        (Some(r#type), _) => match r#type.to_utf8().slice() {
            b"json" => Loader::Json,
            b"jsonc" => Loader::Jsonc,
            b"sqlite" => Loader::Sqlite,
            _ => return None,
        },
        (None, Some(loader)) => loader,
        (None, None) => loader_of_name(bun_paths::basename(path))?,
    };
    let asks_for_more = r#type.is_none() && ImportSuffix::find(query, Some(loader)).is_some();
    if loader == Loader::Sqlite && query.is_empty() {
        return Some(ErrorableResolvedSource::ok(ResolvedSource {
            source_code: bun_core::String::clone_utf8(crate::jsc_hooks::SQLITE_MODULE_SOURCE),
            source_url: specifier.clone(),
            tag: Tag::Esm,
            is_static: true,
            ..Default::default()
        }));
    }
    if asks_for_more || !matches!(loader, Loader::Json | Loader::Jsonc) {
        return None;
    }
    let text = bun_sys::File::read_from(bun_sys::Fd::cwd(), path).ok()?;
    let mut text = text.strip_prefix(b"\xEF\xBB\xBF").unwrap_or(&text).to_vec();
    if loader == Loader::Jsonc && !blank_comments(&mut text) {
        return None;
    }
    Some(ErrorableResolvedSource::ok(ResolvedSource {
        source_code: bun_core::String::clone_utf8(&text),
        source_url: specifier.clone(),
        tag: Tag::JsonForObjectLoader,
        ..Default::default()
    }))
}

/// The module for the WebAssembly file at the absolute path `specifier`, or in a `data:` URL, as the file loader gives it: the path is
/// its default export, and `import source` takes the module source of the bytes there. None for any other file and for one that
/// neither the executable nor the disk has. Out of line: a cut leaves it out together with WebAssembly.
#[inline(never)]
pub(crate) fn load_web_assembly(
    global: &JSGlobalObject,
    specifier: &bun_core::String,
    r#type: Option<&bun_core::String>,
    loader: Option<Loader>,
) -> Option<ErrorableResolvedSource> {
    let specifier_utf8 = specifier.to_utf8();
    let path = specifier_utf8.slice();
    let is_in_url = path.starts_with(b"data:");
    let path = match strings::split_once_char(path, b'?') {
        Some((path, _)) if !is_in_url => path,
        _ => path,
    };
    let is_web_assembly = match (r#type, loader) {
        (Some(r#type), _) => r#type.to_utf8().slice() == b"wasm",
        (None, Some(loader)) => loader == Loader::Wasm,
        (None, None) if is_in_url => bun_resolver::data_url::DataURL::parse_without_check(path)
            .is_ok_and(|url| url.decode_mime_type().category == bun_http_types::MimeType::Category::Wasm),
        (None, None) => path.ends_with(b".wasm"),
    };
    let is_there = || {
        is_in_url
            || path.starts_with(b"/")
                && (crate::jsc_hooks::has_web_assembly_file(path) || bun_sys::exists(path))
    };
    if !is_web_assembly || !is_there() {
        return None;
    }
    Some(match bun_jsc::bun_string_jsc::create_utf8_for_js(global, path) {
        Ok(value) => ErrorableResolvedSource::ok(ResolvedSource {
            jsvalue_for_export: value,
            source_url: specifier.clone(),
            tag: Tag::ExportDefaultObject,
            has_module_source: true,
            ..Default::default()
        }),
        Err(error) => ErrorableResolvedSource::err(global.take_error(error)),
    })
}

/// What [`crate::jsc_hooks::loader_for_path`] says about a name that ends in `.json` or `.jsonc`, and `bun.lock`.
fn loader_of_name(name: &[u8]) -> Option<Loader> {
    let is_config = name.starts_with(b"tsconfig.") || name.starts_with(b"jsconfig.");
    match name {
        b"package.json" | b"bun.lock" => Some(Loader::Jsonc),
        _ if name.ends_with(b".jsonc") => Some(Loader::Jsonc),
        _ if !name.ends_with(b".json") => None,
        _ if is_config => Some(Loader::Jsonc),
        _ => Some(Loader::Json),
    }
}

/// Puts blanks in the place of the comments of JSONC and of the commas behind a last member, so that what is left is JSON.
/// False if there is more that only the parser of JSONC takes: text in single quotes, or no value at all. A comment that does
/// not end stays, so that the engine says where the error in the file is.
fn blank_comments(text: &mut [u8]) -> bool {
    let mut comma = None;
    let mut has_value = false;
    let mut is_behind_value = false;
    let mut at = 0;
    while let Some(&byte) = text.get(at) {
        let rest = &text[at..];
        let comment = match rest {
            [b'/', b'/', ..] => Some(strings::index_of_any(rest, b"\r\n").unwrap_or(rest.len())),
            [b'/', b'*', ..] => match strings::index_of(&rest[2..], b"*/") {
                Some(end) => Some(end + 4),
                None => return true,
            },
            _ => None,
        };
        if let Some(length) = comment {
            for byte in &mut text[at..at + length] {
                if !matches!(byte, b'\r' | b'\n') {
                    *byte = b' ';
                }
            }
            at += length;
            continue;
        }
        match byte {
            b' ' | b'\t' | b'\r' | b'\n' => {}
            b'\'' => return false,
            b'"' => {
                at += 1;
                while let Some(&byte) = text.get(at)
                    && byte != b'"'
                {
                    at += 1 + usize::from(byte == b'\\');
                }
            }
            b'}' | b']' => {
                if let Some(comma) = comma {
                    text[comma] = b' ';
                }
            }
            _ => {}
        }
        if !byte.is_ascii_whitespace() {
            comma = (byte == b',' && is_behind_value).then_some(at);
            is_behind_value = !matches!(byte, b',' | b'[' | b'{' | b':');
            has_value = true;
        }
        at += 1;
    }
    has_value
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn json_with_comments_becomes_json() {
        for (text, expected) in [
            (r#"{"a":1}"#, Some(r#"{"a":1}"#)),
            ("{\"a\":1, // one\n}", Some("{\"a\":1        \n}")),
            (r#"{/*x*/"a":[1,2,],}"#, Some(r#"{     "a":[1,2 ] }"#)),
            ("{\"a\":\"//\\\",}/*\"}", Some("{\"a\":\"//\\\",}/*\"}")),
            ("[1]//", Some("[1]  ")),
            ("[,]", Some("[,]")),
            ("{,}", Some("{,}")),
            ("[1,,]", Some("[1,,]")),
            ("[[],]", Some("[[] ]")),
            ("{'a':1}", None),
            ("[1]/*", Some("[1]/*")),
            (" // one", None),
            ("", None),
        ] {
            let mut bytes = text.as_bytes().to_vec();
            let is_json = blank_comments(&mut bytes);
            let left = is_json.then(|| String::from_utf8(bytes).unwrap());
            assert_eq!(left.as_deref(), expected, "{text}");
        }
    }

    #[test]
    fn the_name_of_a_file_says_whether_it_has_comments() {
        assert_eq!(loader_of_name(b"a.json"), Some(Loader::Json));
        assert_eq!(loader_of_name(b"tsconfig.base.json"), Some(Loader::Jsonc));
        assert_eq!(loader_of_name(b"package.json"), Some(Loader::Jsonc));
        assert_eq!(loader_of_name(b"a.jsonc"), Some(Loader::Jsonc));
        assert_eq!(loader_of_name(b"a.toml"), None);
    }
}

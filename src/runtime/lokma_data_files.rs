//! Data from disk in a program that was cut without its transpiler: JSON, TOML, YAML, JSON5, XML, text, bytes, databases and
//! WebAssembly. `require(path)` of a file of settings loads data and no code, so it is no part of the promise that `--sealed`
//! makes. The engine parses the text of JSON, and the parsers behind `Bun.TOML.parse` and its kin the others. For a database
//! it gets the text of ours that opens the file, as in a program with a transpiler. Every other file that is there is refused
//! aloud (`Bun__createModuleNotCompiledInError` in `src/quickjs/glue/misc.c`).

use core::sync::atomic::{AtomicBool, Ordering};

use bun_ast::Loader;
use bun_bundler::options::ImportSuffix;
use bun_core::strings;
use bun_jsc::resolved_source::Tag;
use bun_jsc::{
    ErrorableResolvedSource, JSGlobalObject, JSUint8Array, JSValue, JsResult, LogJsc as _, ResolvedSource, StringJsc as _,
};

static HAS_PARSERS: AtomicBool = AtomicBool::new(false);

/// Says that the parsers of TOML, YAML, JSON5 and XML are there, as `lokma_tls_use` says it of TLS.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_data_files_use() {
    HAS_PARSERS.store(true, Ordering::Relaxed);
}

/// The loader of an import with this `type`, as `Loader::from_type_attribute` has it for the kinds that are data.
fn loader_of_type(r#type: &[u8]) -> Option<Loader> {
    Some(match r#type {
        b"json" => Loader::Json,
        b"jsonc" => Loader::Jsonc,
        b"json5" => Loader::Json5,
        b"toml" => Loader::Toml,
        b"yaml" => Loader::Yaml,
        b"xml" => Loader::Xml,
        b"text" => Loader::Text,
        b"bytes" => Loader::Binary,
        b"file" => Loader::File,
        b"sqlite" => Loader::Sqlite,
        _ => return None,
    })
}

/// What [`load`] gives, or [`load_web_assembly`] in a program that has WebAssembly.
pub(crate) fn load_any(
    global: &JSGlobalObject,
    specifier: &bun_core::String,
    r#type: Option<&bun_core::String>,
    loader: Option<Loader>,
) -> Option<ErrorableResolvedSource> {
    load(global, specifier, r#type, loader).or_else(|| {
        bun_removable_features::call_removable_or!(
            WebAssembly,
            ReturnDefault,
            { None },
            load_web_assembly,
            global,
            specifier,
            r#type,
            loader
        )
    })
}

/// The module for the file of data at the absolute path `specifier`, with or without a query behind it. None for a file of another
/// kind and where there is none. `type` is what an import has in `with`, `loader` what it is forced to, and `?raw` or
/// `?url` counts where there is no `type`.
fn load(
    global: &JSGlobalObject,
    specifier: &bun_core::String,
    r#type: Option<&bun_core::String>,
    loader: Option<Loader>,
) -> Option<ErrorableResolvedSource> {
    let specifier_utf8 = specifier.to_utf8();
    let whole = specifier_utf8.slice();
    let query = strings::index_of_char_usize(whole, b'?').unwrap_or(whole.len());
    let (path, query) = whole.split_at(query);
    if !path.starts_with(b"/") {
        return None;
    }
    let by_name = match (r#type, loader) {
        (Some(r#type), _) => Some(loader_of_type(r#type.to_utf8().slice())?),
        (None, Some(loader)) => Some(loader),
        (None, None) => loader_of_name(bun_paths::basename(path)),
    };
    let suffix = match r#type {
        Some(_) => None,
        None => ImportSuffix::find(query, by_name),
    };
    let loader = match suffix {
        None => by_name?,
        Some(ImportSuffix::Raw) => Loader::Text,
        Some(ImportSuffix::Url) => Loader::File,
        Some(_) => return None,
    };
    let of_value = |value: JSValue, tag: Tag| {
        ErrorableResolvedSource::ok(ResolvedSource {
            jsvalue_for_export: value,
            source_url: specifier.clone(),
            tag,
            ..Default::default()
        })
    };
    let made = match loader {
        Loader::Sqlite if query.is_empty() => {
            return Some(ErrorableResolvedSource::ok(ResolvedSource {
                source_code: bun_core::String::clone_utf8(crate::jsc_hooks::SQLITE_MODULE_SOURCE),
                source_url: specifier.clone(),
                tag: Tag::Esm,
                is_static: true,
                ..Default::default()
            }));
        }
        Loader::File if bun_sys::exists(path) => {
            bun_jsc::bun_string_jsc::create_utf8_for_js(global, path)
                .map(|value| of_value(value, Tag::ExportDefaultObject))
        }
        Loader::Binary => {
            let bytes = match read(global, path)? {
                Ok(bytes) => bytes,
                Err(error) => return Some(error),
            };
            JSUint8Array::from_bytes_copy(global, &bytes)
                .map(|value| of_value(value, Tag::ExportDefaultOnly))
        }
        Loader::Text => {
            let text = match read_text(global, path)? {
                Ok(text) => text,
                Err(error) => return Some(error),
            };
            bun_core::String::clone_utf8(&text)
                .into_js(global)
                .map(|value| of_value(value, Tag::ExportDefaultOnly))
        }
        Loader::Json | Loader::Jsonc => {
            let text = match read_text(global, path)? {
                Ok(text) => text,
                Err(error) => return Some(error),
            };
            let mut json = text;
            if loader == Loader::Jsonc
                && let Some(value) = parse(global, loader, path, &json)
            {
                value.map(|value| of_value(value, Tag::ExportsObject))
            } else if loader == Loader::Json || (blank_comments(&mut json) && core::str::from_utf8(&json).is_ok()) {
                return Some(ErrorableResolvedSource::ok(ResolvedSource {
                    source_code: bun_core::String::clone_utf8(&json),
                    source_url: specifier.clone(),
                    tag: Tag::JsonForObjectLoader,
                    ..Default::default()
                }));
            } else {
                return None;
            }
        }
        Loader::Toml | Loader::Yaml | Loader::Json5 | Loader::Xml => {
            let text = match read_text(global, path)? {
                Ok(text) => text,
                Err(error) => return Some(error),
            };
            parse(global, loader, path, &text)?
                .map(|value| of_value(value, Tag::ExportsObject))
        }
        _ => return None,
    };
    Some(made.unwrap_or_else(|error| ErrorableResolvedSource::err(global.take_error(error))))
}

/// What the file has. None if there is no file, and for one that cannot be read the error of the whole runtime.
fn read(global: &JSGlobalObject, path: &[u8]) -> Option<Result<Vec<u8>, ErrorableResolvedSource>> {
    let error = match bun_sys::File::read_from(bun_sys::Fd::cwd(), path) {
        Ok(contents) => return Some(Ok(contents)),
        Err(error) if matches!(error.get_errno(), bun_sys::E::ENOENT | bun_sys::E::ENOTDIR) => return None,
        Err(error) => error,
    };
    let log = bun_ast::Log::init();
    log.add_error_fmt(
        None,
        bun_ast::Loc::EMPTY,
        format_args!(
            "Could not read \"{}\": {}",
            bstr::BStr::new(path),
            bun_core::coreutils_error_map::Described(error.name()),
        ),
    );
    let message = format_args!("{} cannot be read", bstr::BStr::new(path));
    let thrown = log.to_js(global, message).unwrap_or_else(|error| global.take_error(error));
    Some(Err(ErrorableResolvedSource::err(thrown)))
}

/// The same as UTF-8 without a byte order mark. A file in UTF-16 with the little end first counts as text, as in the transpiler
/// (`ByteOrderMark::Converted` in `src/resolver/fs.rs`).
fn read_text(global: &JSGlobalObject, path: &[u8]) -> Option<Result<Vec<u8>, ErrorableResolvedSource>> {
    let contents = read(global, path)?;
    Some(contents.map(|bytes| match strings::BOM::detect(&bytes) {
        Some(mark) => mark.remove_and_convert_to_utf8_and_free(bytes),
        None => bytes,
    }))
}

/// What the file has, or None if its parser was left out.
fn parse(global: &JSGlobalObject, loader: Loader, path: &[u8], text: &[u8]) -> Option<JsResult<JSValue>> {
    lokma_data_files_use();
    HAS_PARSERS.load(Ordering::Relaxed).then(|| parse_text(global, loader, path, text))
}

/// Out of line, and a cut leaves it out together with the parsers. What counts as an empty file is the rule of the transpiler
/// (`Transpiler::parse_maybe_return_file_only`).
#[inline(never)]
fn parse_text(global: &JSGlobalObject, loader: Loader, path: &[u8], text: &[u8]) -> JsResult<JSValue> {
    if text.is_empty() || (text.len() < 33 && strings::trim(text, b"\n\r ").is_empty()) {
        return Ok(JSValue::create_empty_object(global, 0));
    }
    if i32::try_from(text.len()).is_err() {
        return Err(global.throw(format_args!("{} is too large", bstr::BStr::new(path))));
    }
    let arena = bun_alloc::Arena::default();
    let mut nodes = bun_ast::ASTMemoryAllocator::borrowing(&arena);
    let _nodes = nodes.enter();
    let log = bun_ast::Log::init();
    let source = bun_ast::Source::init_path_string(path, text);
    let parsed = match loader {
        Loader::Jsonc => bun_parsers::json::parse_jsonc_into_arena(&source, &log, &arena).ok(),
        Loader::Toml => bun_parsers::toml::TOML::parse(&source, &log, &arena, false).ok(),
        Loader::Yaml => {
            bun_parsers::yaml::YAML::parse(&source, &log, &arena, bun_parsers::yaml::CyclicAliases::Reject).ok()
        }
        Loader::Json5 => bun_parsers::json5::JSON5Parser::parse(&source, &log, &arena).ok(),
        _ => {
            let options = bun_parsers::xml::Options {
                compact: true,
                encoding: bun_parsers::xml::InputEncoding::File,
            };
            bun_parsers::xml::XML::parse(&source, &log, &arena, options).ok()
        }
    };
    let Some(root) = parsed else {
        if !log.has_errors() {
            log.add_error_fmt(
                None,
                bun_ast::Loc::EMPTY,
                format_args!("ParseError while building {}", bstr::BStr::new(path)),
            );
        }
        let error = log.to_js(global, format_args!("{} cannot be read", bstr::BStr::new(path)))?;
        return Err(global.throw_value(error));
    };
    bun_js_parser_jsc::expr_to_js(&root, global).map_err(|error| match error {
        bun_ast::ToJSError::JSError => bun_jsc::JsError::Thrown,
        bun_ast::ToJSError::OutOfMemory => global.throw_out_of_memory(),
        error => global.throw_error(bun_jsc::CrateError::from(error), "Failed to convert the module to JavaScript"),
    })
}

/// The module for the WebAssembly file at the absolute path `specifier`, or in a `data:` URL, as the file loader gives it: the path is
/// its default export, and `import source` takes the module source of the bytes there. None for any other file and for one that
/// neither the executable nor the disk has. Out of line: a cut leaves it out together with WebAssembly.
#[inline(never)]
fn load_web_assembly(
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

/// What [`crate::jsc_hooks::loader_for_path`] says about the name of a file, if that is data. None for everything else, also for what
/// Bun runs as code because it does not know the ending.
fn loader_of_name(name: &[u8]) -> Option<Loader> {
    let is_config = name.starts_with(b"tsconfig.") || name.starts_with(b"jsconfig.");
    let ending = name.iter().rposition(|&byte| byte == b'.').map_or(&b""[..], |dot| &name[dot..]);
    match ending {
        _ if matches!(name, b"package.json" | b"bun.lock") => Some(Loader::Jsonc),
        b".json" if is_config => Some(Loader::Jsonc),
        b".json" => Some(Loader::Json),
        b".jsonc" => Some(Loader::Jsonc),
        b".json5" => Some(Loader::Json5),
        b".toml" => Some(Loader::Toml),
        b".yaml" | b".yml" => Some(Loader::Yaml),
        b".xml" => Some(Loader::Xml),
        b".txt" | b".text" => Some(Loader::Text),
        _ => Loader::from_string(ending).filter(|loader| {
            use Loader::{Json, Json5, Jsonc, Text, Toml, Xml, Yaml};
            matches!(loader, Json | Jsonc | Json5 | Toml | Yaml | Xml | Text)
        }),
    }
}

/// For a program whose parsers were left out. Puts blanks in the place of the comments of JSONC and of the commas behind a last member, so that what is left is JSON.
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

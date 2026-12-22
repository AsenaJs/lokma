//! `code_resolver_testing` in a build without the compiler, where it answers `undefined`.

use bun_jsc::JsResult;
use bun_jsc::bindgen::JsScope;

pub(crate) fn resolve_computed_specifier(
    _cx: &mut JsScope<'_>,
    _importer: &[u8],
    _prefix: &[u8],
    _suffix: &[u8],
    _kind: &[u8],
) -> JsResult<Option<Vec<u8>>> {
    Ok(None)
}

pub(crate) fn describe_code_graph(
    _cx: &mut JsScope<'_>,
    _entry_points: &[u8],
    _conditions: &[u8],
    _threads: i32,
    _defines: &[u8],
    _features: &[u8],
    _working_directory: &[u8],
) -> JsResult<Option<Vec<u8>>> {
    Ok(None)
}

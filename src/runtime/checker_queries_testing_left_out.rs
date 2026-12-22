//! `checker_queries_testing` in a build without the compiler, where it answers `undefined`.

use bun_jsc::JsResult;
use bun_jsc::bindgen::JsScope;

pub(crate) fn describe_checker_queries(
    _cx: &mut JsScope<'_>,
    _entry_point: &[u8],
    _threads: Option<i32>,
) -> JsResult<Option<Vec<u8>>> {
    Ok(None)
}

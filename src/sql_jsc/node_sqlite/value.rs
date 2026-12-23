//! Between JS values and SQL values, with the rules of Node: a number is always REAL, `undefined` and booleans are no
//! SQL values, and an integer that a number cannot hold is refused.

use core::ffi::c_int;

use bun_jsc::ErrorCode;

use crate::jsc::{JSGlobalObject, JSType, JSValue, JsResult};
use crate::node_sqlite::error::coded;
use crate::sqlite::error::text_to_js;
use crate::sqlite::ffi;
use crate::sqlite::value::{Sink, Source};

const MAX_SAFE_INTEGER: u64 = (1 << 53) - 1;

pub(crate) fn to_js(
    global: &JSGlobalObject,
    source: Source,
    use_big_ints: bool,
) -> JsResult<JSValue> {
    match source.kind() {
        ffi::INTEGER => {
            let value = source.integer();
            if use_big_ints {
                return JSValue::from_int64_no_truncate(global, value);
            }
            if value.unsigned_abs() > MAX_SAFE_INTEGER {
                return Err(coded(
                    global,
                    ErrorCode::OUT_OF_RANGE,
                    format_args!(
                        "Value is too large to be represented as a JavaScript number: {value}"
                    ),
                ));
            }
            Ok(JSValue::js_number(value as f64))
        }
        ffi::FLOAT => Ok(JSValue::js_number(source.real())),
        ffi::TEXT => text_to_js(global, source.bytes(true)),
        ffi::BLOB => bun_jsc::ArrayBuffer::create_uint8_array(global, source.bytes(false)),
        _ => Ok(JSValue::NULL),
    }
}

pub(crate) enum Converted {
    /// The result code of SQLite.
    Code(c_int),
    BigIntTooLarge,
    Unsupported,
}

pub(crate) fn from_js(global: &JSGlobalObject, sink: Sink, value: JSValue) -> JsResult<Converted> {
    if value.is_number() {
        return Ok(Converted::Code(sink.real(value.as_number())));
    }
    if value.is_string_literal() {
        let view = value.to_js_string_view(global)?;
        return Ok(Converted::Code(sink.text(&view.to_utf8())));
    }
    if value.is_null() {
        return Ok(Converted::Code(sink.null()));
    }
    if value.is_big_int() {
        if !value.is_big_int_in_int64_range(i64::MIN, i64::MAX) {
            return Ok(Converted::BigIntTooLarge);
        }
        return Ok(Converted::Code(sink.integer(value.to_int64())));
    }
    if let Some(buffer) = value.as_array_buffer(global)
        && buffer.typed_array_type != JSType::ArrayBuffer
    {
        return Ok(Converted::Code(sink.blob(buffer.byte_slice())));
    }
    Ok(Converted::Unsupported)
}

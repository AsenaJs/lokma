//! Between JS values and SQL values.

use core::ffi::{c_char, c_int, c_void};

use crate::jsc::{JSGlobalObject, JSValue, JsResult};
use crate::sqlite::error::text_to_js;
use crate::sqlite::ffi;

/// Where an SQL value comes from: a column of the current row, or an argument of a user function.
#[derive(Clone, Copy)]
pub(crate) enum Source {
    Column(*mut ffi::sqlite3_stmt, c_int),
    Argument(*mut ffi::sqlite3_value),
}

impl Source {
    pub(crate) fn kind(self) -> c_int {
        unsafe {
            match self {
                Source::Column(statement, column) => ffi::sqlite3_column_type(statement, column),
                Source::Argument(value) => ffi::sqlite3_value_type(value),
            }
        }
    }

    pub(crate) fn integer(self) -> i64 {
        unsafe {
            match self {
                Source::Column(statement, column) => ffi::sqlite3_column_int64(statement, column),
                Source::Argument(value) => ffi::sqlite3_value_int64(value),
            }
        }
    }

    pub(crate) fn real(self) -> f64 {
        unsafe {
            match self {
                Source::Column(statement, column) => ffi::sqlite3_column_double(statement, column),
                Source::Argument(value) => ffi::sqlite3_value_double(value),
            }
        }
    }

    fn length(self) -> usize {
        let length = unsafe {
            match self {
                Source::Column(statement, column) => ffi::sqlite3_column_bytes(statement, column),
                Source::Argument(value) => ffi::sqlite3_value_bytes(value),
            }
        };
        usize::try_from(length).unwrap_or(0)
    }

    /// The bytes of a TEXT or a BLOB. SQLite keeps them until the next step, or the end of the callback.
    pub(crate) fn bytes<'a>(self, is_text: bool) -> &'a [u8] {
        let length = self.length();
        if length == 0 {
            return b"";
        }
        unsafe {
            let pointer: *const u8 = match (self, is_text) {
                (Source::Column(statement, column), true) => {
                    ffi::sqlite3_column_text(statement, column)
                }
                (Source::Column(statement, column), false) => {
                    ffi::sqlite3_column_blob(statement, column).cast()
                }
                (Source::Argument(value), true) => ffi::sqlite3_value_text(value),
                (Source::Argument(value), false) => ffi::sqlite3_value_blob(value).cast(),
            };
            if pointer.is_null() {
                b""
            } else {
                core::slice::from_raw_parts(pointer, length)
            }
        }
    }
}

/// An integer as a number, or as a BigInt for `safeIntegers`.
pub(crate) fn integer_to_js(
    global: &JSGlobalObject,
    value: i64,
    safe_integers: bool,
) -> JsResult<JSValue> {
    if safe_integers {
        JSValue::from_int64_no_truncate(global, value)
    } else {
        Ok(JSValue::js_number(value as f64))
    }
}

/// A copy of `bytes` as a `Uint8Array`.
fn bytes_to_js(global: &JSGlobalObject, bytes: &[u8]) -> JsResult<JSValue> {
    bun_jsc::ArrayBuffer::create_uint8_array(global, bytes)
}

pub(crate) fn to_js(
    global: &JSGlobalObject,
    source: Source,
    safe_integers: bool,
) -> JsResult<JSValue> {
    match source.kind() {
        ffi::INTEGER => integer_to_js(global, source.integer(), safe_integers),
        ffi::FLOAT => Ok(JSValue::js_number(source.real())),
        ffi::TEXT => text_to_js(global, source.bytes(true)),
        ffi::BLOB => bytes_to_js(global, source.bytes(false)),
        _ => Ok(JSValue::NULL),
    }
}

/// What `raw()` makes of a value: its bytes, or `null`.
pub(crate) fn to_js_bytes(global: &JSGlobalObject, source: Source) -> JsResult<JSValue> {
    match source.kind() {
        ffi::INTEGER => bytes_to_js(global, &source.integer().to_le_bytes()),
        ffi::FLOAT => bytes_to_js(global, &source.real().to_le_bytes()),
        ffi::TEXT => bytes_to_js(global, source.bytes(true)),
        ffi::BLOB => bytes_to_js(global, source.bytes(false)),
        _ => Ok(JSValue::NULL),
    }
}

/// Where an SQL value goes: a parameter of a statement, or the result of a user function.
#[derive(Clone, Copy)]
pub(crate) enum Sink {
    Parameter(*mut ffi::sqlite3_stmt, c_int),
    Result(*mut ffi::sqlite3_context),
}

impl Sink {
    pub(crate) fn null(self) -> c_int {
        unsafe {
            match self {
                Sink::Parameter(statement, index) => ffi::sqlite3_bind_null(statement, index),
                Sink::Result(context) => {
                    ffi::sqlite3_result_null(context);
                    ffi::OK
                }
            }
        }
    }

    pub(crate) fn integer(self, value: i64) -> c_int {
        unsafe {
            match self {
                Sink::Parameter(statement, index) => {
                    ffi::sqlite3_bind_int64(statement, index, value)
                }
                Sink::Result(context) => {
                    ffi::sqlite3_result_int64(context, value);
                    ffi::OK
                }
            }
        }
    }

    pub(crate) fn real(self, value: f64) -> c_int {
        unsafe {
            match self {
                Sink::Parameter(statement, index) => {
                    ffi::sqlite3_bind_double(statement, index, value)
                }
                Sink::Result(context) => {
                    ffi::sqlite3_result_double(context, value);
                    ffi::OK
                }
            }
        }
    }

    /// SQLite copies the bytes: script can free the memory before the statement runs.
    pub(crate) fn text(self, utf8: &[u8]) -> c_int {
        let pointer = utf8.as_ptr().cast::<c_char>();
        let length = utf8.len() as u64;
        unsafe {
            match self {
                Sink::Parameter(statement, index) => ffi::sqlite3_bind_text64(
                    statement,
                    index,
                    pointer,
                    length,
                    ffi::transient(),
                    ffi::UTF8,
                ),
                Sink::Result(context) => {
                    ffi::sqlite3_result_text64(
                        context,
                        pointer,
                        length,
                        ffi::transient(),
                        ffi::UTF8,
                    );
                    ffi::OK
                }
            }
        }
    }

    /// As `text`. A null pointer, which a detached buffer has, would bind NULL, so "" stands in for it.
    pub(crate) fn blob(self, bytes: &[u8]) -> c_int {
        let pointer: *const c_void = if bytes.is_empty() {
            c"".as_ptr().cast()
        } else {
            bytes.as_ptr().cast()
        };
        let length = bytes.len() as u64;
        unsafe {
            match self {
                Sink::Parameter(statement, index) => {
                    ffi::sqlite3_bind_blob64(statement, index, pointer, length, ffi::transient())
                }
                Sink::Result(context) => {
                    ffi::sqlite3_result_blob64(context, pointer, length, ffi::transient());
                    ffi::OK
                }
            }
        }
    }
}

pub(crate) enum Converted {
    /// The result code of SQLite.
    Code(c_int),
    /// Not a value that SQL has.
    Unsupported,
}

pub(crate) fn from_js(
    global: &JSGlobalObject,
    sink: Sink,
    value: JSValue,
    safe_integers: bool,
) -> JsResult<Converted> {
    if value.is_int32() {
        return Ok(Converted::Code(sink.integer(i64::from(value.to_int32()))));
    }
    if value.is_number() {
        let number = value.as_number();
        let is_safe_integer = number.trunc() == number && number.abs() <= 9007199254740991.0;
        let is_negative_zero = number == 0.0 && number.is_sign_negative();
        return Ok(Converted::Code(if is_safe_integer && !is_negative_zero {
            sink.integer(number as i64)
        } else {
            sink.real(number)
        }));
    }
    if value.is_string_literal() {
        let view = value.to_js_string_view(global)?;
        return Ok(Converted::Code(sink.text(&view.to_utf8())));
    }
    if value.is_undefined_or_null() {
        return Ok(Converted::Code(sink.null()));
    }
    if value.is_boolean() {
        return Ok(Converted::Code(sink.integer(i64::from(value.to_boolean()))));
    }
    if value.is_big_int() {
        if safe_integers && !value.is_big_int_in_int64_range(i64::MIN, i64::MAX) {
            let digits = value.to_bun_string(global)?;
            return Err(
                global.throw_value(global.create_range_error_instance(format_args!(
                    "BigInt value '{digits}' is out of range"
                ))),
            );
        }
        return Ok(Converted::Code(sink.integer(value.to_int64())));
    }
    if let Some(buffer) = value.as_array_buffer(global) {
        return Ok(Converted::Code(sink.blob(buffer.byte_slice())));
    }
    Ok(Converted::Unsupported)
}

/// The bytes of `text` without its NUL.
pub(crate) fn has_nul(text: &[u8]) -> bool {
    bun_core::strings::index_of_char_usize(text, 0).is_some()
}

//! The errors of `node:sqlite`, in the shape that Node gives them.

use core::ffi::c_int;

use bstr::ByteSlice;
use bun_jsc::ErrorCode;

use crate::jsc::{JSGlobalObject, JSValue, JsError, JsResult};
use crate::sqlite::error::{c_bytes, text_to_js};
use crate::sqlite::ffi;

/// `ERR_SQLITE_ERROR` with the extended result code and its English text. `applyChangeset()` is the one caller that
/// gives no text.
pub(crate) fn error_object(
    global: &JSGlobalObject,
    code: c_int,
    message: &[u8],
    with_description: bool,
) -> JsResult<JSValue> {
    let error = global
        .err(
            ErrorCode::SQLITE_ERROR,
            format_args!("{}", message.to_str_lossy()),
        )
        .to_js();
    error.put(global, "errcode", JSValue::js_number(f64::from(code)));
    if with_description {
        let description = unsafe { c_bytes(ffi::sqlite3_errstr(code)) };
        error.put(global, "errstr", text_to_js(global, description)?);
    }
    Ok(error)
}

fn throw(global: &JSGlobalObject, error: JsResult<JSValue>) -> JsError {
    match error {
        Ok(error) => global.throw_value(error),
        Err(error) => error,
    }
}

pub(crate) fn throw_message(global: &JSGlobalObject, code: c_int, message: &[u8]) -> JsError {
    throw(global, error_object(global, code, message, true))
}

/// The error that `code` names.
pub(crate) fn throw_code(global: &JSGlobalObject, code: c_int) -> JsError {
    let message = unsafe { c_bytes(ffi::sqlite3_errstr(code)) };
    throw_message(global, code, message)
}

/// The error of the last call on `db`.
pub(crate) fn throw_database_error(global: &JSGlobalObject, db: *mut ffi::sqlite3) -> JsError {
    let (code, message) = unsafe {
        (
            ffi::sqlite3_extended_errcode(db),
            c_bytes(ffi::sqlite3_errmsg(db)),
        )
    };
    throw_message(global, code, message)
}

/// For a function that reports failure in its result `code` alone. The message of the handle is used only when its
/// code agrees, so an earlier error is never reported in its place.
pub(crate) fn throw_result(
    global: &JSGlobalObject,
    db: *mut ffi::sqlite3,
    code: c_int,
) -> JsError {
    let on_handle = if db.is_null() {
        ffi::OK
    } else {
        unsafe { ffi::sqlite3_extended_errcode(db) }
    };
    if on_handle & 0xff == code & 0xff {
        return throw_database_error(global, db);
    }
    throw_code(global, code)
}

/// `ERR_INVALID_STATE` with the message as it is.
pub(crate) fn invalid_state(global: &JSGlobalObject, message: &str) -> JsError {
    global
        .err(ErrorCode::INVALID_STATE, format_args!("{message}"))
        .throw()
}

pub(crate) fn coded(
    global: &JSGlobalObject,
    code: ErrorCode,
    message: core::fmt::Arguments<'_>,
) -> JsError {
    global.err(code, message).throw()
}

/// `The "<name>" argument must be <what>.`
pub(crate) fn invalid_argument(global: &JSGlobalObject, name: &str, what: &str) -> JsError {
    coded(
        global,
        ErrorCode::INVALID_ARG_TYPE,
        format_args!("The \"{name}\" argument must be {what}."),
    )
}

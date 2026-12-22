//! The errors of `process` that no shared helper describes.

use core::ffi::{c_char, c_int};

use bun_core::EncodedSlice;
use bun_jsc::{EncodedSliceJsc as _, ErrorCode, JSGlobalObject, JSValue, JsError, JsResult};

/// An `Error` with the name `SystemError`, and with `syscall` and `errno` as properties.
fn create_system_error(
    global: &JSGlobalObject,
    message: core::fmt::Arguments<'_>,
    syscall: &'static str,
    errno: c_int,
) -> JSValue {
    let error = global.create_error_instance(message);
    let text = |text: &'static str| EncodedSlice::latin1(text.as_bytes()).to_js(global);
    error.put(global, b"syscall", text(syscall));
    error.put(global, b"errno", JSValue::js_number_from_int32(errno));
    error.put_non_enumerable(global, b"name", text("SystemError"));
    error
}

/// `message` stands alone, and the error has no `code`.
#[cold]
pub(crate) fn throw_system_error_with_message(
    global: &JSGlobalObject,
    message: &'static str,
    syscall: &'static str,
    errno: c_int,
) -> JsError {
    let error = create_system_error(global, format_args!("{message}"), syscall, errno);
    global.throw_value(error)
}

/// The name of an error number, empty if it has none, and what the system says of it.
///
/// `strerror` and `uv_strerror` return text that ends with NUL, and it is copied before anything calls either again.
pub(crate) fn describe_errno(errno: c_int) -> (&'static str, String) {
    #[cfg(unix)]
    let (name, description) = (
        bun_sys::SystemErrno::init(i64::from(errno)),
        unsafe { libc::strerror(errno) }.cast_const(),
    );
    #[cfg(windows)]
    let (name, description) = {
        unsafe extern "C" {
            safe fn uv_strerror(errno: c_int) -> *const c_char;
        }
        (bun_sys::SystemErrno::init(errno), uv_strerror(errno))
    };
    let description: *const c_char = description;
    let description = unsafe { bun_core::ffi::cstr(description) };
    (
        name.map_or("", Into::into),
        description.to_string_lossy().into_owned(),
    )
}

/// "`syscall`() failed: ENAME: its description"
#[cold]
pub(crate) fn throw_system_error(
    global: &JSGlobalObject,
    syscall: &'static str,
    errno: c_int,
) -> JsError {
    let (name, description) = describe_errno(errno);
    let message = format_args!("{syscall}() failed: {name}: {description}");
    let error = create_system_error(global, message, syscall, errno);
    let code = EncodedSlice::latin1(name.as_bytes()).to_js(global);
    error.put(global, b"code", code);
    global.throw_value(error)
}

/// What an error calls the value of that name: a property if the name has a dot.
fn kind_of(name: &str) -> &'static str {
    if bun_core::strings::contains_char(name.as_bytes(), b'.') {
        "property"
    } else {
        "argument"
    }
}

/// "The argument '`name`' `reason`. Received .."
#[cold]
pub(crate) fn invalid_arg_value(
    global: &JSGlobalObject,
    code: ErrorCode,
    name: &str,
    value: JSValue,
    reason: &str,
) -> JsResult<JSValue> {
    let received = JSGlobalObject::inspect_for_error_message(global, value)?;
    let kind = kind_of(name);
    let message = format_args!("The {kind} '{name}' {reason}. Received {received}");
    Ok(global.err(code, message).to_js())
}

/// Throws what [`invalid_arg_value`] makes.
#[cold]
pub(crate) fn throw_invalid_arg_value(
    global: &JSGlobalObject,
    code: ErrorCode,
    name: &str,
    value: JSValue,
    reason: &str,
) -> JsError {
    match invalid_arg_value(global, code, name, value, reason) {
        Ok(error) => global.throw_value(error),
        Err(error) => error,
    }
}

/// "The "`name`" argument must be `expected`. Received .."
#[cold]
pub(crate) fn throw_invalid_arg_type(
    global: &JSGlobalObject,
    name: &str,
    expected: &str,
    value: JSValue,
) -> JsError {
    let received = match JSGlobalObject::determine_specific_type(global, value) {
        Ok(received) => received,
        Err(error) => return error,
    };
    let kind = kind_of(name);
    global
        .err(
            ErrorCode::INVALID_ARG_TYPE,
            format_args!("The \"{name}\" {kind} must be {expected}. Received {received}"),
        )
        .throw()
}

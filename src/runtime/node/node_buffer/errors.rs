//! The errors of `lib/internal/errors.js` that `Buffer` and `StringDecoder` throw.

use bun_core::fmt as bun_fmt;
use bun_jsc::{ErrorCode, JSGlobalObject, JSValue, JsError, JsResult};

pub(crate) fn invalid_arg_type(
    global: &JSGlobalObject,
    name: &str,
    expected: &str,
    actual: JSValue,
) -> JsError {
    match JSGlobalObject::determine_specific_type(global, actual) {
        Ok(received) => global
            .err(
                ErrorCode::INVALID_ARG_TYPE,
                format_args!(
                    "The \"{name}\" argument must be of type {expected}. Received {received}"
                ),
            )
            .throw(),
        Err(error) => error,
    }
}

pub(crate) fn invalid_arg_instance(
    global: &JSGlobalObject,
    name: &str,
    expected: &str,
    actual: JSValue,
) -> JsError {
    match JSGlobalObject::determine_specific_type(global, actual) {
        Ok(received) => global
            .err(
                ErrorCode::INVALID_ARG_TYPE,
                format_args!(
                    "The \"{name}\" argument must be an instance of {expected}. Received {received}"
                ),
            )
            .throw(),
        Err(error) => error,
    }
}

/// `addNumericalSeparator`: groups the digits of an integer in threes.
fn separated(digits: &[u8]) -> String {
    let sign = usize::from(digits.first() == Some(&b'-'));
    let length = digits.len();
    let mut out = String::with_capacity(length + length / 3);
    for (i, &digit) in digits.iter().enumerate() {
        if i > sign && (length - i) % 3 == 0 {
            out.push('_');
        }
        out.push(char::from(digit));
    }
    out
}

pub(crate) fn out_of_range(
    global: &JSGlobalObject,
    name: &str,
    range: core::fmt::Arguments<'_>,
    received: core::fmt::Arguments<'_>,
) -> JsError {
    global
        .err(
            ErrorCode::OUT_OF_RANGE,
            format_args!(
                "The value of \"{name}\" is out of range. It must be {range}. Received {received}"
            ),
        )
        .throw()
}

pub(crate) fn out_of_range_number(
    global: &JSGlobalObject,
    name: &str,
    range: core::fmt::Arguments<'_>,
    received: f64,
) -> JsError {
    out_of_range(
        global,
        name,
        range,
        format_args!("{}", bun_fmt::NodeNumber(received)),
    )
}

pub(crate) fn out_of_range_bigint(
    global: &JSGlobalObject,
    name: &str,
    range: core::fmt::Arguments<'_>,
    received: JSValue,
) -> JsError {
    let digits = match received.to_bun_string(global) {
        Ok(digits) => digits.to_owned_slice(),
        Err(error) => return error,
    };
    let magnitude = digits.strip_prefix(b"-").unwrap_or(&digits);
    let beyond_32_bits =
        magnitude.len() > 10 || (magnitude.len() == 10 && magnitude > b"4294967296".as_slice());
    let shown = if beyond_32_bits {
        separated(&digits)
    } else {
        String::from_utf8_lossy(&digits).into_owned()
    };
    out_of_range(global, name, range, format_args!("{shown}n"))
}

/// `validateNumber` and `validateInteger` print their bounds as `>= min && <= max`.
pub(crate) fn not_between(
    global: &JSGlobalObject,
    name: &str,
    min: f64,
    max: f64,
    received: f64,
) -> JsError {
    out_of_range_number(
        global,
        name,
        format_args!(">= {} && <= {}", bun_fmt::double(min), bun_fmt::double(max)),
        received,
    )
}

/// `boundsError` prints them as `>= min and <= max`.
pub(crate) fn outside(
    global: &JSGlobalObject,
    name: &str,
    min: f64,
    max: f64,
    received: f64,
) -> JsError {
    out_of_range_number(
        global,
        name,
        format_args!(
            ">= {} and <= {}",
            bun_fmt::double(min),
            bun_fmt::double(max)
        ),
        received,
    )
}

pub(crate) fn index_out_of_range(global: &JSGlobalObject) -> JsError {
    global
        .err(ErrorCode::OUT_OF_RANGE, format_args!("Index out of range"))
        .throw()
}

pub(crate) fn buffer_out_of_bounds(global: &JSGlobalObject, name: Option<&str>) -> JsError {
    match name {
        Some(name) => global
            .err(
                ErrorCode::BUFFER_OUT_OF_BOUNDS,
                format_args!("\"{name}\" is outside of buffer bounds"),
            )
            .throw(),
        None => global
            .err(
                ErrorCode::BUFFER_OUT_OF_BOUNDS,
                format_args!("Attempt to access memory outside buffer bounds"),
            )
            .throw(),
    }
}

pub(crate) fn unknown_encoding(global: &JSGlobalObject, name: &bun_core::String) -> JsError {
    global
        .err(
            ErrorCode::UNKNOWN_ENCODING,
            format_args!("Unknown encoding: {name}"),
        )
        .throw()
}

pub(crate) fn invalid_arg_value(global: &JSGlobalObject, name: &str, value: JSValue) -> JsError {
    match JSGlobalObject::inspect_for_error_message(global, value) {
        Ok(received) => global
            .err(
                ErrorCode::INVALID_ARG_VALUE,
                format_args!("The argument '{name}' is invalid. Received {received}"),
            )
            .throw(),
        Err(error) => error,
    }
}

pub(crate) fn invalid_this(global: &JSGlobalObject, class: &str, method: &str) -> JsError {
    global
        .err(
            ErrorCode::INVALID_THIS,
            format_args!("Can only call {class}.{method} on instances of {class}"),
        )
        .throw()
}

pub(crate) fn not_enough_arguments(global: &JSGlobalObject) -> JsError {
    global
        .err(
            ErrorCode::MISSING_ARGS,
            format_args!("Not enough arguments"),
        )
        .throw()
}

pub(crate) fn type_error<T>(
    global: &JSGlobalObject,
    message: core::fmt::Arguments<'_>,
) -> JsResult<T> {
    Err(global.throw_type_error(message))
}

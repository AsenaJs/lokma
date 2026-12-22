//! The checks of Node's `lib/internal/validators.js` for native code, with its error codes and messages.
//! `src/js/internal/validators.ts` reaches them through `node_validators.bind.ts`, C++ through `Bun::V`, and
//! Rust through [`JsScope`].

use core::ffi::{CStr, c_char};

use bun_core::fmt::NodeNumber;
use bun_core::{EncodedSlice, String, strings};

use crate::bindgen::{self, JsLocal, JsScope};
use crate::js_value::ProxyField;
use crate::{
    AbortSignal, ErrorCode, JSGlobalObject, JSType, JSValue, JsError, JsResult, StringBuilder,
    StringJsc,
};

const MIN_SAFE_INTEGER: f64 = crate::MIN_SAFE_INTEGER as f64;
const MAX_SAFE_INTEGER: f64 = crate::MAX_SAFE_INTEGER as f64;

const ALLOW_NULLABLE: i32 = 1 << 0;
const ALLOW_ARRAY: i32 = 1 << 1;
const ALLOW_FUNCTION: i32 = 1 << 2;

/// What a message calls the argument.
#[derive(Clone, Copy)]
pub(crate) enum Name<'n> {
    /// ASCII.
    Literal(&'n [u8]),
    /// Converted with `ToString` when a message needs it, which can run JavaScript.
    Value(JSValue),
}

impl Name<'_> {
    fn to_string(self, global: &JSGlobalObject) -> JsResult<String> {
        match self {
            Name::Literal(ascii) => Ok(String::clone_latin1(ascii)),
            Name::Value(value) => value.to_bun_string(global),
        }
    }
}

/// An error message, which can hold any text of the program.
struct Message(StringBuilder);

impl Message {
    fn text(&mut self, ascii: &[u8]) {
        self.0.append_latin1(ascii);
    }

    fn string(&mut self, string: &String) {
        self.0.append_string(string);
    }

    /// As `ToString` prints a number.
    fn double(&mut self, number: f64) {
        self.0.append_double(number);
    }

    /// The received value of `ERR_OUT_OF_RANGE`, which groups the digits of a large integer.
    fn out_of_range_number(&mut self, number: f64) {
        self.text(NodeNumber(number).to_string().as_bytes());
    }

    /// As `ERR_INVALID_ARG_TYPE` describes what was received.
    fn specific_type(&mut self, global: &JSGlobalObject, value: JSValue) -> JsResult<()> {
        self.string(&JSGlobalObject::determine_specific_type(global, value)?);
        Ok(())
    }

    /// As `util.inspect` shows it: a string is quoted.
    fn inspected(&mut self, global: &JSGlobalObject, value: JSValue) -> JsResult<()> {
        self.string(&JSGlobalObject::inspect_for_error_message(global, value)?);
        Ok(())
    }

    /// As [`inspected`](Self::inspected), but a string is itself.
    fn plain(&mut self, global: &JSGlobalObject, value: JSValue) -> JsResult<()> {
        self.string(&plain_text(global, value)?);
        Ok(())
    }
}

fn plain_text(global: &JSGlobalObject, value: JSValue) -> JsResult<String> {
    if value.is_string_literal() {
        return value.to_bun_string(global);
    }
    JSGlobalObject::inspect_for_error_message(global, value)
}

#[cold]
#[inline(never)]
fn throw(
    global: &JSGlobalObject,
    code: ErrorCode,
    compose: impl FnOnce(&mut Message) -> JsResult<()>,
) -> JsError {
    let mut message = Message(StringBuilder::init());
    let composed = compose(&mut message)
        .and_then(|()| message.0.to_string(global))
        .and_then(|value| value.to_bun_string(global));
    match composed {
        Ok(text) => global.throw_value(code.with_message(global, &text)),
        Err(error) => error,
    }
}

/// `throw new ERR_INVALID_ARG_VALUE(name, value, reason)`, where `name` is an argument.
pub(crate) fn invalid_arg_value(
    global: &JSGlobalObject,
    name: &[u8],
    value: JSValue,
    reason: &[u8],
) -> JsError {
    throw(global, ErrorCode::INVALID_ARG_VALUE, |message| {
        message.text(b"The argument '");
        message.text(name);
        message.text(b"' ");
        message.text(reason);
        message.text(b". Received ");
        message.inspected(global, value)
    })
}

/// Whether `expected` names no type, and reads as "must be an X".
fn is_phrase(expected: &[u8]) -> bool {
    strings::contains_char(expected, b' ')
        && !strings::contains(expected, b", ")
        && !strings::contains(expected, b" or ")
}

fn ends_with_argument(name: &String) -> bool {
    const SUFFIX: &[u8] = b" argument";
    let Some(start) = name.length().checked_sub(SUFFIX.len()) else {
        return false;
    };
    SUFFIX
        .iter()
        .enumerate()
        .all(|(i, &byte)| name.char_at(start + i) == u16::from(byte))
}

fn argument_or_property(name: &String) -> &'static [u8] {
    if name.index_of_ascii_char(b'.').is_some() {
        b"property"
    } else {
        b"argument"
    }
}

/// `throw new ERR_INVALID_ARG_TYPE(name, expected, value)`
pub(crate) fn invalid_arg_type(
    global: &JSGlobalObject,
    name: Name<'_>,
    expected: &[u8],
    value: JSValue,
) -> JsError {
    throw(global, ErrorCode::INVALID_ARG_TYPE, |message| {
        let name = name.to_string(global)?;
        message.text(b"The ");
        if ends_with_argument(&name) {
            message.string(&name);
        } else {
            message.text(b"\"");
            message.string(&name);
            message.text(b"\" ");
            message.text(argument_or_property(&name));
        }
        message.text(b" must be ");
        if !is_phrase(expected) {
            message.text(b"of type ");
        } else if expected.iter().any(u8::is_ascii_uppercase) {
            message.text(b"an ");
        }
        message.text(expected);
        message.text(b". Received ");
        message.specific_type(global, value)
    })
}

/// As [`invalid_arg_type`], with "an instance of" for "of type".
pub(crate) fn invalid_arg_instance(
    global: &JSGlobalObject,
    name: Name<'_>,
    expected: &[u8],
    value: JSValue,
) -> JsError {
    throw(global, ErrorCode::INVALID_ARG_TYPE, |message| {
        let name = name.to_string(global)?;
        message.text(b"The \"");
        message.string(&name);
        message.text(b"\" ");
        message.text(argument_or_property(&name));
        message.text(b" must be an instance of ");
        message.text(expected);
        message.text(b". Received ");
        message.specific_type(global, value)
    })
}

fn out_of_range(
    global: &JSGlobalObject,
    name: Name<'_>,
    range: impl FnOnce(&mut Message),
    received: f64,
) -> JsError {
    throw(global, ErrorCode::OUT_OF_RANGE, |message| {
        let name = name.to_string(global)?;
        message.text(b"The value of \"");
        message.string(&name);
        message.text(b"\" is out of range. It must be ");
        range(message);
        message.text(b". Received ");
        message.out_of_range_number(received);
        Ok(())
    })
}

fn not_an_integer(global: &JSGlobalObject, name: Name<'_>, value: f64) -> JsError {
    out_of_range(global, name, |message| message.text(b"an integer"), value)
}

fn outside(global: &JSGlobalObject, name: Name<'_>, min: f64, max: f64, value: f64) -> JsError {
    let range = |message: &mut Message| {
        message.text(b">= ");
        message.double(min);
        message.text(b" && <= ");
        message.double(max);
    };
    out_of_range(global, name, range, value)
}

fn number(global: &JSGlobalObject, value: JSValue, name: Name<'_>) -> JsResult<f64> {
    if !value.is_number() {
        return Err(invalid_arg_type(global, name, b"number", value));
    }
    Ok(value.as_number())
}

fn number_or(global: &JSGlobalObject, bound: JSValue, otherwise: f64) -> JsResult<f64> {
    if bound.is_undefined() {
        return Ok(otherwise);
    }
    bound.to_number(global)
}

/// An integer between `min` and `max`, which default to what `default_min` and `default_max` say.
fn integer_between(
    global: &JSGlobalObject,
    value: JSValue,
    name: Name<'_>,
    (min, default_min): (JSValue, f64),
    (max, default_max): (JSValue, f64),
) -> JsResult<()> {
    let number = number(global, value, name)?;
    let min = number_or(global, min, default_min)?;
    let max = number_or(global, max, default_max)?;
    if number % 1.0 != 0.0 {
        return Err(not_an_integer(global, name, number));
    }
    if number < min || number > max {
        return Err(outside(global, name, min, max, number));
    }
    Ok(())
}

pub(crate) fn integer(
    global: &JSGlobalObject,
    value: JSValue,
    name: Name<'_>,
    min: JSValue,
    max: JSValue,
) -> JsResult<()> {
    integer_between(
        global,
        value,
        name,
        (min, MIN_SAFE_INTEGER),
        (max, MAX_SAFE_INTEGER),
    )
}

pub(crate) fn int32(
    global: &JSGlobalObject,
    value: JSValue,
    name: Name<'_>,
    min: JSValue,
    max: JSValue,
) -> JsResult<()> {
    if value.is_int32() && min.is_undefined() && max.is_undefined() {
        return Ok(());
    }
    integer_between(
        global,
        value,
        name,
        (min, f64::from(i32::MIN)),
        (max, f64::from(i32::MAX)),
    )
}

pub(crate) fn uint32(
    global: &JSGlobalObject,
    value: JSValue,
    name: Name<'_>,
    positive: JSValue,
) -> JsResult<()> {
    let number = number(global, value, name)?;
    if number % 1.0 != 0.0 {
        return Err(not_an_integer(global, name, number));
    }
    let min = if !positive.is_undefined() && positive.to_boolean() {
        1.0
    } else {
        0.0
    };
    let max = f64::from(u32::MAX);
    if number < min || number > max {
        return Err(outside(global, name, min, max, number));
    }
    Ok(())
}

/// A number inside the bounds that are not `undefined` or `null`. `NaN` is inside none.
pub(crate) fn number_in_range(
    global: &JSGlobalObject,
    value: JSValue,
    name: Name<'_>,
    min: JSValue,
    max: JSValue,
) -> JsResult<()> {
    let number = number(global, value, name)?;
    let min_number = min.to_number(global)?;
    let max_number = max.to_number(global)?;
    let min = (!min.is_undefined_or_null()).then_some(min_number);
    let max = (!max.is_undefined_or_null()).then_some(max_number);
    let below = min.is_some_and(|min| number < min);
    let above = max.is_some_and(|max| number > max);
    if !(below || above || (number.is_nan() && (min.is_some() || max.is_some()))) {
        return Ok(());
    }
    Err(match (min, max) {
        (Some(min), Some(max)) => outside(global, name, min, max, number),
        (Some(min), None) => {
            let range = |message: &mut Message| {
                message.text(b">= ");
                message.double(min);
            };
            out_of_range(global, name, range, number)
        }
        (None, max) => {
            let range = |message: &mut Message| {
                message.text(b"<= ");
                message.double(max.unwrap_or(f64::NAN));
            };
            out_of_range(global, name, range, number)
        }
    })
}

/// `false` for `undefined` and `NaN`, `true` for another finite number, and an error for the rest.
pub(crate) fn finite_number(
    global: &JSGlobalObject,
    value: JSValue,
    name: Name<'_>,
) -> JsResult<bool> {
    if value.is_undefined() {
        return Ok(false);
    }
    let number = number(global, value, name)?;
    if number.is_infinite() {
        let range = |message: &mut Message| message.text(b"a finite number");
        return Err(out_of_range(global, name, range, number));
    }
    Ok(!number.is_nan())
}

pub(crate) fn string(global: &JSGlobalObject, value: JSValue, name: Name<'_>) -> JsResult<()> {
    if !value.is_string_literal() {
        return Err(invalid_arg_type(global, name, b"string", value));
    }
    Ok(())
}

pub(crate) fn function(global: &JSGlobalObject, value: JSValue, name: Name<'_>) -> JsResult<()> {
    if !value.is_callable() {
        return Err(invalid_arg_type(global, name, b"function", value));
    }
    Ok(())
}

pub(crate) fn boolean(global: &JSGlobalObject, value: JSValue, name: Name<'_>) -> JsResult<()> {
    if !value.is_boolean() {
        return Err(invalid_arg_type(global, name, b"boolean", value));
    }
    Ok(())
}

/// `Array.isArray()`: true for a proxy of an array, and an error for a revoked proxy.
pub(crate) fn is_array_through_proxies(global: &JSGlobalObject, mut value: JSValue) -> JsResult<bool> {
    loop {
        if value.is_array() {
            return Ok(true);
        }
        if !value.is_cell() || value.js_type() != JSType::ProxyObject {
            return Ok(false);
        }
        if value
            .get_proxy_internal_field(ProxyField::Handler)
            .is_null()
        {
            return Err(global.throw_type_error(format_args!(
                "Array.isArray cannot be called on a Proxy that has been revoked"
            )));
        }
        value = value.get_proxy_internal_field(ProxyField::Target);
    }
}

/// An object that is no array and no function.
pub(crate) fn plain_object(
    global: &JSGlobalObject,
    value: JSValue,
    name: Name<'_>,
) -> JsResult<()> {
    let is_array = is_array_through_proxies(global, value)?;
    if value.is_null() || is_array || value.is_callable() || !value.is_object() {
        return Err(invalid_arg_type(global, name, b"object", value));
    }
    Ok(())
}

fn array_of_at_least<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
    name: Name<'_>,
    min_length: JSValue,
) -> JsResult<()> {
    let global = cx.global();
    if !is_array_through_proxies(global, value.to_js())? {
        return Err(invalid_arg_instance(global, name, b"Array", value.to_js()));
    }
    let length = get_length_property(cx, value)?;
    let global = cx.global();
    let length = length.to_number(global)?;
    let min_length = number_or(global, min_length, 0.0)?;
    if length < min_length {
        return Err(throw(global, ErrorCode::INVALID_ARG_VALUE, |message| {
            match name {
                Name::Literal(ascii) => {
                    let name = name.to_string(global)?;
                    message.text(b"The ");
                    message.text(argument_or_property(&name));
                    message.text(b" '");
                    message.text(ascii);
                }
                Name::Value(value) => {
                    message.text(b"The argument '");
                    message.specific_type(global, value)?;
                }
            }
            message.text(b"' must be longer than ");
            message.double(min_length);
            message.text(b". Received ");
            message.inspected(global, value.to_js())
        }));
    }
    Ok(())
}

/// `value.length`
fn get_length_property<'a>(cx: &mut JsScope<'a>, value: JsLocal<'a>) -> JsResult<JSValue> {
    match value.as_object() {
        Some(object) => Ok(object.get_named(cx, "length")?.to_js()),
        None => Ok(JSValue::UNDEFINED),
    }
}

pub(crate) fn validate_integer<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
    name: JsLocal<'a>,
    min: JsLocal<'a>,
    max: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    integer(
        cx.global(),
        value.to_js(),
        Name::Value(name.to_js()),
        min.to_js(),
        max.to_js(),
    )?;
    Ok(())
}

pub(crate) fn validate_number<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
    name: JsLocal<'a>,
    min: JsLocal<'a>,
    max: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    number_in_range(
        cx.global(),
        value.to_js(),
        Name::Value(name.to_js()),
        min.to_js(),
        max.to_js(),
    )?;
    Ok(())
}

pub(crate) fn validate_int32<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
    name: JsLocal<'a>,
    min: JsLocal<'a>,
    max: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    int32(
        cx.global(),
        value.to_js(),
        Name::Value(name.to_js()),
        min.to_js(),
        max.to_js(),
    )?;
    Ok(())
}

pub(crate) fn validate_uint32<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
    name: JsLocal<'a>,
    positive: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    uint32(
        cx.global(),
        value.to_js(),
        Name::Value(name.to_js()),
        positive.to_js(),
    )?;
    Ok(())
}

pub(crate) fn validate_finite_number<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
    name: JsLocal<'a>,
) -> bindgen::Result<'a, bool> {
    Ok(finite_number(
        cx.global(),
        value.to_js(),
        Name::Value(name.to_js()),
    )?)
}

/// The number, or `fallback` for `undefined` and `NaN`.
pub(crate) fn check_ranges_or_get_default<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
    name: JsLocal<'a>,
    lower: JsLocal<'a>,
    upper: JsLocal<'a>,
    fallback: JsLocal<'a>,
) -> bindgen::Result<'a, JsLocal<'a>> {
    let global = cx.global();
    let name = Name::Value(name.to_js());
    if !finite_number(global, value.to_js(), name)? {
        return Ok(fallback);
    }
    let number = value.to_js().as_number();
    let lower = lower.to_js().to_number(global)?;
    let upper = upper.to_js().to_number(global)?;
    if number < lower || number > upper {
        let range = |message: &mut Message| {
            message.text(b">= ");
            message.double(lower);
            message.text(b" and <= ");
            message.double(upper);
        };
        return Err(out_of_range(global, name, range, number).into());
    }
    Ok(value)
}

/// What `String.prototype.trim` removes, for the ports that are only that.
fn is_port_space(unit: u16) -> bool {
    matches!(
        unit,
        0x09..=0x0D
            | 0x20
            | 0x85
            | 0xA0
            | 0x1680
            | 0x2000..=0x200A
            | 0x2028
            | 0x2029
            | 0x202F
            | 0x205F
            | 0xFEFF
    )
}

/// A string counts for the number that it converts to.
pub(crate) fn validate_port<'a>(
    cx: &mut JsScope<'a>,
    port: JsLocal<'a>,
    name: JsLocal<'a>,
    allow_zero: JsLocal<'a>,
) -> bindgen::Result<'a, u16> {
    let global = cx.global();
    let port = port.to_js();
    let allow_zero = allow_zero.to_js();
    let allow_zero = allow_zero.is_undefined() || allow_zero.to_boolean();
    let name = name.to_js();
    let bad_port = || {
        throw(global, ErrorCode::SOCKET_BAD_PORT, |message| {
            if name.is_undefined() {
                message.text(b"Port");
            } else {
                message.plain(global, name)?;
            }
            message.text(if allow_zero {
                b" should be >= 0 and < 65536. Received "
            } else {
                b" should be > 0 and < 65536. Received "
            });
            message.plain(global, port)
        })
    };
    if port.is_string_literal() {
        let text = port.to_bun_string(global)?;
        if (0..text.length()).all(|i| is_port_space(text.char_at(i))) {
            return Err(bad_port().into());
        }
    } else if !port.is_number() {
        return Err(bad_port().into());
    }
    let number = port.to_number(global)?;
    let lowest = if allow_zero { 0.0 } else { 1.0 };
    if number % 1.0 != 0.0 || number < lowest || number > f64::from(u16::MAX) {
        return Err(bad_port().into());
    }
    Ok(number as u16)
}

/// `options` is a sum of `ALLOW_NULLABLE`, `ALLOW_ARRAY` and `ALLOW_FUNCTION`.
pub(crate) fn validate_object<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
    name: JsLocal<'a>,
    options: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    let value = value.to_js();
    if value.is_cell() && value.js_type() == JSType::FinalObject {
        return Ok(());
    }
    let global = cx.global();
    let options = options.to_js();
    let options = if options.is_int32() {
        options.as_int32()
    } else {
        0
    };
    let allows = |option: i32| options & option != 0;
    if allows(ALLOW_ARRAY) && value.is_array() {
        return Ok(());
    }
    let passes = if value.is_null() {
        if allows(ALLOW_NULLABLE) {
            return Ok(());
        }
        false
    } else if value.is_callable() {
        if allows(ALLOW_FUNCTION) {
            return Ok(());
        }
        false
    } else {
        (allows(ALLOW_ARRAY) || !is_array_through_proxies(global, value)?) && value.is_object()
    };
    if !passes {
        return Err(invalid_arg_type(global, Name::Value(name.to_js()), b"object", value).into());
    }
    Ok(())
}

pub(crate) fn validate_buffer<'a>(
    cx: &mut JsScope<'a>,
    buffer: JsLocal<'a>,
    name: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    let buffer = buffer.to_js();
    if buffer.is_undefined()
        || (buffer.is_cell()
            && buffer.js_type().is_array_buffer_like()
            && buffer.js_type() != JSType::ArrayBuffer)
    {
        return Ok(());
    }
    let name = match name.to_js() {
        name if name.is_undefined() => Name::Literal(b"buffer"),
        name => Name::Value(name),
    };
    let expected = b"Buffer, TypedArray, or DataView";
    Err(invalid_arg_instance(cx.global(), name, expected, buffer).into())
}

/// An object that is no `AbortSignal` passes for one if it has a property `aborted`, its own or inherited.
pub(crate) fn validate_abort_signal<'a>(
    cx: &mut JsScope<'a>,
    signal: JsLocal<'a>,
    name: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    let signal = signal.to_js();
    if signal.is_undefined() {
        return Ok(());
    }
    let global = cx.global();
    if signal.is_object()
        && (AbortSignal::from_js(&signal).is_some()
            || signal.has_property_value(global, String::static_("aborted").to_js(global)?)?)
    {
        return Ok(());
    }
    Err(invalid_arg_type(global, Name::Value(name.to_js()), b"AbortSignal", signal).into())
}

pub(crate) fn validate_array<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
    name: JsLocal<'a>,
    min_length: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    let min_length = min_length.to_js();
    if min_length.is_undefined() && value.to_js().is_array() {
        return Ok(());
    }
    array_of_at_least(cx, value, Name::Value(name.to_js()), min_length)?;
    Ok(())
}

pub(crate) fn validate_one_of<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
    name: JsLocal<'a>,
    one_of: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    let global = cx.global();
    let value = value.to_js();
    let one_of = one_of.to_js();
    if !one_of.is_array() {
        let values = Name::Literal(b"values");
        return Err(invalid_arg_type(global, values, b"Array", one_of).into());
    }
    for index in 0..array_length(global, one_of)? {
        let element = one_of.get_index(global, index)?;
        if element == value || same_value_zero(global, value, element)? {
            return Ok(());
        }
    }
    let name = name.to_js();
    Err(throw(global, ErrorCode::INVALID_ARG_VALUE, |message| {
        let name = plain_text(global, name)?;
        message.text(b"The ");
        message.text(argument_or_property(&name));
        message.text(b" '");
        message.string(&name);
        message.text(b"' must be one of: ");
        let length = array_length(global, one_of)?;
        for index in 0..length {
            let element = one_of.get_index(global, index)?;
            if element.is_string_literal() {
                message.text(b"'");
                message.plain(global, element)?;
                message.text(b"'");
            } else {
                message.plain(global, element)?;
            }
            if index + 1 < length {
                message.text(b", ");
            }
        }
        message.text(b". Received ");
        message.inspected(global, value)
    })
    .into())
}

/// The length of an array, which a getter of an element can change.
fn array_length(global: &JSGlobalObject, array: JSValue) -> JsResult<u32> {
    let length = array.get_length(global)?;
    Ok(u32::try_from(length).unwrap_or(u32::MAX))
}

fn same_value_zero(global: &JSGlobalObject, a: JSValue, b: JSValue) -> JsResult<bool> {
    if a.is_number() && b.is_number() {
        let (a, b) = (a.as_number(), b.as_number());
        return Ok(a == b || (a.is_nan() && b.is_nan()));
    }
    a.is_same_value(b, global)
}

/// The length that data to be read as "hex" has: characters of a string, elements of a view, bytes of an
/// `ArrayBuffer`, or `ToLength` of the `length` of another object.
fn hex_data_length<'a>(cx: &mut JsScope<'a>, data: JsLocal<'a>) -> JsResult<u64> {
    const MAX_LENGTH: f64 = MAX_SAFE_INTEGER;
    let value = data.to_js();
    let global = cx.global();
    if value.is_string_literal() {
        return value.get_length(global);
    }
    if let Some(buffer) = value.as_array_buffer(global) {
        return Ok(buffer.len as u64);
    }
    if !value.is_object() {
        return Ok(0);
    }
    let length = get_length_property(cx, data)?.to_number(cx.global())?;
    Ok(if length > 0.0 {
        length.min(MAX_LENGTH) as u64
    } else {
        0
    })
}

/// Data that is to be read as "hex" has an even length.
pub(crate) fn validate_encoding<'a>(
    cx: &mut JsScope<'a>,
    data: JsLocal<'a>,
    encoding: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    let encoding = encoding.to_js();
    if !encoding.is_string_literal() {
        return Ok(());
    }
    let name = encoding.to_bun_string(cx.global())?;
    let name = name.to_encoded_slice();
    let is = |spelling: &[u8]| name.eq_ignore_ascii_case(EncodedSlice::latin1(spelling));
    if !(is(b"hex") || is(b"hex\0")) {
        return Ok(());
    }
    let length = hex_data_length(cx, data)?;
    if length % 2 == 0 {
        return Ok(());
    }
    let global = cx.global();
    Err(throw(global, ErrorCode::INVALID_ARG_VALUE, |message| {
        message.text(b"The argument 'encoding' is invalid for data of length ");
        message.text(length.to_string().as_bytes());
        message.text(b". Received ");
        message.inspected(global, encoding)
    })
    .into())
}

/// # Safety
/// `literal` is null, or points to a NUL-terminated string that outlives the result.
unsafe fn name_from_cpp<'n>(literal: *const c_char, value: JSValue) -> Name<'n> {
    if literal.is_null() {
        return Name::Value(value);
    }
    Name::Literal(unsafe { CStr::from_ptr(literal) }.to_bytes())
}

/// Defines what `Bun::V` calls. It returns `undefined`, or nothing with the error thrown. The name is `literal`,
/// or the value `name` where `literal` is null. The function is unsafe to call because `literal` must be null or a
/// string literal of C++, which is what `Bun::V::Name` holds.
macro_rules! for_cpp {
    ($symbol:ident, $check:ident $(, $argument:ident)*) => {
        #[unsafe(no_mangle)]
        unsafe extern "C" fn $symbol(
            global: &JSGlobalObject,
            value: JSValue,
            literal: *const c_char,
            name: JSValue,
            $($argument: JSValue,)*
        ) -> JSValue {
            let name = unsafe { name_from_cpp(literal, name) };
            crate::host_fn::to_js_host_call(global, || {
                $check(global, value, name $(, $argument)*).map(|()| JSValue::UNDEFINED)
            })
        }
    };
}

fn array(global: &JSGlobalObject, value: JSValue, name: Name<'_>) -> JsResult<()> {
    JsScope::of(global, |cx| {
        let value = JsLocal::new(&cx.heap, value);
        array_of_at_least(cx, value, name, JSValue::UNDEFINED)
    })
}

for_cpp!(Bun__V__validateInteger, integer, min, max);
for_cpp!(Bun__V__validateNumber, number_in_range, min, max);
for_cpp!(Bun__V__validateInt32, int32, min, max);
for_cpp!(Bun__V__validateUint32, uint32, positive);
for_cpp!(Bun__V__validateString, string);
for_cpp!(Bun__V__validateFunction, function);
for_cpp!(Bun__V__validateBoolean, boolean);
for_cpp!(Bun__V__validateObject, plain_object);
for_cpp!(Bun__V__validateArray, array);

/// `Bun::V::validateOneOf` of numbers, whose message names no received value. The function is unsafe to call
/// because `literal` must be a string literal of C++, and `one_of` must point to `count` numbers.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__V__validateOneOf(
    global: &JSGlobalObject,
    value: JSValue,
    literal: *const c_char,
    one_of: *const i32,
    count: usize,
) -> JSValue {
    let (name, one_of) = unsafe {
        (
            CStr::from_ptr(literal).to_bytes(),
            core::slice::from_raw_parts(one_of, count),
        )
    };
    if value.is_number() && one_of.iter().any(|&n| f64::from(n) == value.as_number()) {
        return JSValue::UNDEFINED;
    }
    crate::host_fn::to_js_host_call(global, || {
        Err(throw(global, ErrorCode::INVALID_ARG_VALUE, |message| {
            let name_string = String::clone_latin1(name);
            message.text(b"The ");
            message.text(argument_or_property(&name_string));
            message.text(b" '");
            message.text(name);
            message.text(b"' must be one of: ");
            for (index, n) in one_of.iter().enumerate() {
                if index != 0 {
                    message.text(b", ");
                }
                message.text(n.to_string().as_bytes());
            }
            Ok(())
        }))
    })
}

impl<'a> JsScope<'a> {
    /// `validateArray()` of Node's lib/internal/validators.js.
    pub fn validate_array(&mut self, value: JsLocal<'a>, name: &'static CStr) -> JsResult<()> {
        let realm = self.default_realm();
        array_of_at_least(
            realm,
            value,
            Name::Literal(name.to_bytes()),
            JSValue::UNDEFINED,
        )
    }

    /// `validateObject()` of the same.
    pub fn validate_object(&mut self, value: JsLocal<'a>, name: &'static CStr) -> JsResult<()> {
        let global = self.default_realm().global();
        plain_object(global, value.to_js(), Name::Literal(name.to_bytes()))
    }

    /// `throw new ERR_INVALID_ARG_TYPE(name, expected, value)`
    #[cold]
    pub fn throw_invalid_arg_type(
        &mut self,
        name: &'static CStr,
        expected: &'static CStr,
        value: JsLocal<'a>,
    ) -> JsError {
        let name = Name::Literal(name.to_bytes());
        invalid_arg_type(self.global(), name, expected.to_bytes(), value.to_js())
    }

    /// As [`throw_invalid_arg_type`](Self::throw_invalid_arg_type), with "an instance of" for "of type".
    #[cold]
    pub fn throw_invalid_arg_instance(
        &mut self,
        name: &'static CStr,
        expected: &'static CStr,
        value: JsLocal<'a>,
    ) -> JsError {
        let name = Name::Literal(name.to_bytes());
        invalid_arg_instance(self.global(), name, expected.to_bytes(), value.to_js())
    }
}

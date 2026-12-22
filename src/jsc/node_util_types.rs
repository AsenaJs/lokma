//! The functions of `node:util/types`, and what `src/js` takes of `util` and `assert` from native code.
//!
//! A question about the type of a cell is answered with [`JSValue::js_type`]. One about its class, or
//! about the function it was made from, is asked of the engine.

use crate::bindgen::{JsLocal, JsScope};
use crate::crypto_key::{JSCryptoKey, JSKeyObject};
use crate::js_array_buffer::JSArrayBuffer;
use crate::webcore::EventTarget;
use crate::{BuildMessage, JSGlobalObject, JSType, JSValue, JsResult, ResolveMessage, host_fn};

unsafe extern "C" {
    safe fn Bun__JSValue__isNapiExternal(value: JSValue) -> bool;
    safe fn Bun__JSValue__isBigIntObject(value: JSValue) -> bool;
    safe fn Bun__JSValue__isSymbolObject(value: JSValue) -> bool;
    safe fn Bun__JSValue__isAsyncFunction(value: JSValue) -> bool;
    safe fn Bun__JSValue__isGeneratorFunction(value: JSValue) -> bool;
    safe fn Bun__JSValue__isGeneratorObject(value: JSValue) -> bool;
    safe fn Bun__JSValue__isModuleNamespaceObject(value: JSValue) -> bool;
    safe fn Bun__JSValue__isErrorPrototype(value: JSValue) -> bool;
    safe fn Bun__JSValue__hasErrorToStringTag(global: &JSGlobalObject, value: JSValue) -> bool;
    safe fn Bun__JSValue__boxedPrimitiveValue(value: JSValue) -> JSValue;
    safe fn Bun__deepEqualsNodeStrict(a: JSValue, b: JSValue, global: &JSGlobalObject) -> bool;
    safe fn Bun__deepEqualsNodeStrictSkipProto(
        a: JSValue,
        b: JSValue,
        global: &JSGlobalObject,
    ) -> bool;
}

/// The [[NumberData]], [[BooleanData]], [[StringData]], [[BigIntData]] or [[SymbolData]] of an
/// object that wraps a primitive. No script runs.
pub(crate) fn boxed_primitive_value(value: JSValue) -> Option<JSValue> {
    let inner = Bun__JSValue__boxedPrimitiveValue(value);
    (!inner.is_empty()).then_some(inner)
}

#[inline]
fn has_type(value: JsLocal<'_>, kind: JSType) -> bool {
    value.to_js().js_type() == kind
}

#[inline]
fn has_type_between(value: JsLocal<'_>, first: JSType, last: JSType) -> bool {
    (first.0..=last.0).contains(&value.to_js().js_type().0)
}

pub(crate) fn is_external(value: JsLocal<'_>) -> bool {
    Bun__JSValue__isNapiExternal(value.to_js())
}

pub(crate) fn is_date(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::JSDate)
}

pub(crate) fn is_arguments_object(value: JsLocal<'_>) -> bool {
    matches!(
        value.to_js().js_type(),
        JSType::DirectArguments | JSType::ScopedArguments | JSType::ClonedArguments
    )
}

pub(crate) fn is_big_int_object(value: JsLocal<'_>) -> bool {
    Bun__JSValue__isBigIntObject(value.to_js())
}

pub(crate) fn is_boolean_object(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::BooleanObject)
}

pub(crate) fn is_number_object(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::NumberObject)
}

pub(crate) fn is_string_object(value: JsLocal<'_>) -> bool {
    matches!(
        value.to_js().js_type(),
        JSType::StringObject | JSType::DerivedStringObject
    )
}

pub(crate) fn is_symbol_object(value: JsLocal<'_>) -> bool {
    Bun__JSValue__isSymbolObject(value.to_js())
}

/// `ResolveMessage` and `BuildMessage` do not extend `Error` and count as one all the same
/// (https://github.com/oven-sh/bun/issues/11780).
pub(crate) fn is_native_error(value: JsLocal<'_>) -> bool {
    let value = value.to_js();
    value.js_type() == JSType::ErrorInstance
        || value.is::<ResolveMessage>()
        || value.is::<BuildMessage>()
}

pub(crate) fn is_reg_exp(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::RegExpObject)
}

pub(crate) fn is_async_function(value: JsLocal<'_>) -> bool {
    Bun__JSValue__isAsyncFunction(value.to_js())
}

pub(crate) fn is_generator_function(value: JsLocal<'_>) -> bool {
    Bun__JSValue__isGeneratorFunction(value.to_js())
}

pub(crate) fn is_generator_object(value: JsLocal<'_>) -> bool {
    Bun__JSValue__isGeneratorObject(value.to_js())
}

pub(crate) fn is_promise(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::JSPromise)
}

pub(crate) fn is_map(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Map)
}

pub(crate) fn is_set(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Set)
}

pub(crate) fn is_map_iterator(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::MapIterator)
}

pub(crate) fn is_set_iterator(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::SetIterator)
}

pub(crate) fn is_weak_map(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::WeakMap)
}

pub(crate) fn is_weak_set(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::WeakSet)
}

pub(crate) fn is_array_buffer(value: JsLocal<'_>) -> bool {
    value
        .downcast::<JSArrayBuffer>()
        .is_some_and(|buffer| !buffer.is_shared())
}

pub(crate) fn is_data_view(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::DataView)
}

pub(crate) fn is_shared_array_buffer(value: JsLocal<'_>) -> bool {
    value
        .downcast::<JSArrayBuffer>()
        .is_some_and(|buffer| buffer.is_shared())
}

pub(crate) fn is_proxy(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::ProxyObject)
}

pub(crate) fn is_module_namespace_object(value: JsLocal<'_>) -> bool {
    Bun__JSValue__isModuleNamespaceObject(value.to_js())
}

pub(crate) fn is_any_array_buffer(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::ArrayBuffer)
}

pub(crate) fn is_boxed_primitive(value: JsLocal<'_>) -> bool {
    boxed_primitive_value(value.to_js()).is_some()
}

pub(crate) fn is_array_buffer_view(value: JsLocal<'_>) -> bool {
    has_type_between(value, JSType::MIN_TYPED_ARRAY, JSType::MAX_TYPED_ARRAY)
}

pub(crate) fn is_typed_array(value: JsLocal<'_>) -> bool {
    has_type_between(value, JSType::Int8Array, JSType::BigUint64Array)
}

pub(crate) fn is_uint8_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Uint8Array)
}

pub(crate) fn is_uint8_clamped_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Uint8ClampedArray)
}

pub(crate) fn is_uint16_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Uint16Array)
}

pub(crate) fn is_uint32_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Uint32Array)
}

pub(crate) fn is_int8_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Int8Array)
}

pub(crate) fn is_int16_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Int16Array)
}

pub(crate) fn is_int32_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Int32Array)
}

pub(crate) fn is_float16_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Float16Array)
}

pub(crate) fn is_float32_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Float32Array)
}

pub(crate) fn is_float64_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::Float64Array)
}

pub(crate) fn is_big_int64_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::BigInt64Array)
}

pub(crate) fn is_big_uint64_array(value: JsLocal<'_>) -> bool {
    has_type(value, JSType::BigUint64Array)
}

pub(crate) fn is_key_object(value: JsLocal<'_>) -> bool {
    value.downcast::<JSKeyObject>().is_some()
}

pub(crate) fn is_crypto_key(value: JsLocal<'_>) -> bool {
    value.downcast::<JSCryptoKey>().is_some()
}

pub(crate) fn is_event_target(value: JsLocal<'_>) -> bool {
    value.to_js().is::<EventTarget>()
}

/// Node's deprecated `util.isError`: an error, or an object whose `@@toStringTag` reads "Error"
/// without a getter running, or one whose prototype is an error. A proxy is asked for its prototype.
pub(crate) fn is_error<'a>(cx: &mut JsScope<'a>, value: JsLocal<'a>) -> JsResult<bool> {
    let value = value.to_js();
    if !value.is_cell() {
        return Ok(false);
    }
    if value.js_type() == JSType::ErrorInstance {
        return Ok(true);
    }
    let global = cx.global();
    if host_fn::from_js_host_call_generic(global, || {
        Bun__JSValue__hasErrorToStringTag(global, value)
    })? {
        return Ok(true);
    }
    let prototype = value.get_prototype(global)?;
    Ok(prototype.is_cell()
        && (prototype.js_type() == JSType::ErrorInstance
            || Bun__JSValue__isErrorPrototype(prototype)))
}

/// `util.isDeepStrictEqual`: `Bun.deepEquals` in strict mode, which also compares prototypes unless
/// `skip_prototype` is true (node's `kStrictWithoutPrototypes`).
pub(crate) fn is_deep_strict_equal<'a>(
    cx: &mut JsScope<'a>,
    actual: JsLocal<'a>,
    expected: JsLocal<'a>,
    skip_prototype: bool,
) -> JsResult<bool> {
    let global = cx.global();
    let (actual, expected) = (actual.to_js(), expected.to_js());
    host_fn::from_js_host_call_generic(global, || {
        if skip_prototype {
            Bun__deepEqualsNodeStrictSkipProto(actual, expected, global)
        } else {
            Bun__deepEqualsNodeStrict(actual, expected, global)
        }
    })
}

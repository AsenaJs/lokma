//! The modules whose exports native code makes, one function for each.
//!
//! A function returns an object whose own properties are the exports of the module, `default` first.
//! The module loader of the engine turns it into a module: `require()` answers with `default`, and a
//! module that keeps one `default` for the whole realm takes the values of its other exports from it.

use bun_core::EncodedSlice;

use crate::bindgen::JsScope;
use crate::generated_bindgen::event_target::{js_AbortController, js_AbortSignal};
use crate::generated_bindgen::node_util_types as util_types;
use crate::node_constants::{self, Constant, Group};
use crate::{JSFunction, JSGlobalObject, JSHostFn, JSValue, JsResult, StringJsc, host_fn};

unsafe extern "C" {
    safe fn Bun__JSValue__freeze(global: &JSGlobalObject, object: JSValue);
    safe fn Bun__JSObject__defineNonConfigurable(
        global: &JSGlobalObject,
        object: JSValue,
        name: &EncodedSlice<'_>,
        value: JSValue,
    );
}

fn util_types_functions() -> [(&'static str, JSHostFn); 44] {
    [
        ("isExternal", util_types::jsFunctionIsExternal),
        ("isDate", util_types::jsFunctionIsDate),
        ("isArgumentsObject", util_types::jsFunctionIsArgumentsObject),
        ("isBigIntObject", util_types::jsFunctionIsBigIntObject),
        ("isBooleanObject", util_types::jsFunctionIsBooleanObject),
        ("isNumberObject", util_types::jsFunctionIsNumberObject),
        ("isStringObject", util_types::jsFunctionIsStringObject),
        ("isSymbolObject", util_types::jsFunctionIsSymbolObject),
        ("isNativeError", util_types::jsFunctionIsNativeError),
        ("isRegExp", util_types::jsFunctionIsRegExp),
        ("isAsyncFunction", util_types::jsFunctionIsAsyncFunction),
        (
            "isGeneratorFunction",
            util_types::jsFunctionIsGeneratorFunction,
        ),
        ("isGeneratorObject", util_types::jsFunctionIsGeneratorObject),
        ("isPromise", util_types::jsFunctionIsPromise),
        ("isMap", util_types::jsFunctionIsMap),
        ("isSet", util_types::jsFunctionIsSet),
        ("isMapIterator", util_types::jsFunctionIsMapIterator),
        ("isSetIterator", util_types::jsFunctionIsSetIterator),
        ("isWeakMap", util_types::jsFunctionIsWeakMap),
        ("isWeakSet", util_types::jsFunctionIsWeakSet),
        ("isArrayBuffer", util_types::jsFunctionIsArrayBuffer),
        ("isDataView", util_types::jsFunctionIsDataView),
        (
            "isSharedArrayBuffer",
            util_types::jsFunctionIsSharedArrayBuffer,
        ),
        ("isProxy", util_types::jsFunctionIsProxy),
        (
            "isModuleNamespaceObject",
            util_types::jsFunctionIsModuleNamespaceObject,
        ),
        ("isAnyArrayBuffer", util_types::jsFunctionIsAnyArrayBuffer),
        ("isBoxedPrimitive", util_types::jsFunctionIsBoxedPrimitive),
        ("isArrayBufferView", util_types::jsFunctionIsArrayBufferView),
        ("isTypedArray", util_types::jsFunctionIsTypedArray),
        ("isUint8Array", util_types::jsFunctionIsUint8Array),
        (
            "isUint8ClampedArray",
            util_types::jsFunctionIsUint8ClampedArray,
        ),
        ("isUint16Array", util_types::jsFunctionIsUint16Array),
        ("isUint32Array", util_types::jsFunctionIsUint32Array),
        ("isInt8Array", util_types::jsFunctionIsInt8Array),
        ("isInt16Array", util_types::jsFunctionIsInt16Array),
        ("isInt32Array", util_types::jsFunctionIsInt32Array),
        ("isFloat16Array", util_types::jsFunctionIsFloat16Array),
        ("isFloat32Array", util_types::jsFunctionIsFloat32Array),
        ("isFloat64Array", util_types::jsFunctionIsFloat64Array),
        ("isBigInt64Array", util_types::jsFunctionIsBigInt64Array),
        ("isBigUint64Array", util_types::jsFunctionIsBigUint64Array),
        ("isKeyObject", util_types::jsFunctionIsKeyObject),
        ("isCryptoKey", util_types::jsFunctionIsCryptoKey),
        ("isEventTarget", util_types::jsFunctionIsEventTarget),
    ]
}

/// `node:util/types`
#[unsafe(no_mangle)]
extern "C" fn Bun__NativeModule__utilTypes(global: &JSGlobalObject) -> JSValue {
    let functions = util_types_functions();
    let default = JSValue::create_empty_object(global, functions.len());
    let exports = JSValue::create_empty_object(global, functions.len() + 1);
    exports.put(global, b"default", default);
    for (name, implementation) in functions {
        let function = JSFunction::create(global, name, implementation, 1, Default::default());
        default.put(global, name.as_bytes(), function);
        exports.put(global, name.as_bytes(), function);
    }
    exports
}

/// Gives `put` the constants of `only`, or all of them.
fn for_each_constant(
    global: &JSGlobalObject,
    only: Option<Group>,
    put: &mut dyn FnMut(&'static [u8], JSValue),
) -> JsResult<()> {
    let mut result = Ok(());
    node_constants::for_each(&mut |group, name, constant| {
        if result.is_err() || only.is_some_and(|only| only != group) {
            return;
        }
        let value = match constant {
            Constant::Number(number) => Ok(JSValue::js_number(number)),
            Constant::Text(text) => bun_core::String::static_(text).to_js(global),
        };
        match value {
            Ok(value) => put(name.as_bytes(), value),
            Err(error) => result = Err(error),
        }
    });
    result
}

fn create_constants(global: &JSGlobalObject) -> JsResult<JSValue> {
    let default = JSValue::create_empty_object(global, 0);
    let exports = JSValue::create_empty_object(global, 0);
    exports.put(global, b"default", default);
    for_each_constant(global, None, &mut |name, value| {
        default.put(global, name, value);
        exports.put(global, name, value);
    })?;
    host_fn::from_js_host_call_generic(global, || Bun__JSValue__freeze(global, default))?;
    Ok(exports)
}

fn create_binding_constants(global: &JSGlobalObject) -> JsResult<JSValue> {
    const UV_UDP_REUSEADDR: f64 = 4.0;
    let object = || JSValue::create_empty_object_with_null_prototype(global);
    let object_of = |groups: &[Group]| -> JsResult<JSValue> {
        let made = object();
        for &group in groups {
            for_each_constant(global, Some(group), &mut |name, value| {
                made.put(global, name, value)
            })?;
        }
        Ok(made)
    };
    let object_of_numbers = |numbers: &[(&'static str, f64)]| {
        let made = object();
        for &(name, number) in numbers {
            made.put(global, name.as_bytes(), JSValue::js_number(number));
        }
        made
    };

    let constants = object();
    let os = object();
    constants.put(global, b"os", os);
    os.put(
        global,
        b"UV_UDP_REUSEADDR",
        JSValue::js_number(UV_UDP_REUSEADDR),
    );
    os.put(global, b"dlopen", object_of(&[Group::Dlopen])?);
    os.put(global, b"errno", object_of(&[Group::Errno])?);
    os.put(global, b"signals", object_of(&[Group::Signals])?);
    os.put(global, b"priority", object_of(&[Group::Priority])?);
    constants.put(global, b"fs", object_of(&[Group::Fs])?);
    let crypto = object_of(&[Group::OpenSsl, Group::OldOpenSsl, Group::Tls])?;
    constants.put(global, b"crypto", crypto);
    constants.put(global, b"zlib", object_of_numbers(&node_constants::ZLIB));
    constants.put(global, b"trace", object_of_numbers(&node_constants::TRACE));
    Ok(constants)
}

/// `process.binding("constants")`. The realm keeps what this returns.
#[unsafe(no_mangle)]
extern "C" fn ProcessBindingConstants__create(global: &JSGlobalObject) -> JSValue {
    host_fn::to_js_host_call(global, || create_binding_constants(global))
}

/// `node:constants`, whose object is frozen.
#[unsafe(no_mangle)]
extern "C" fn Bun__NativeModule__constants(global: &JSGlobalObject) -> JSValue {
    host_fn::to_js_host_call(global, || create_constants(global))
}

fn create_abort_controller(global: &JSGlobalObject) -> JsResult<JSValue> {
    let (controller, signal) = host_fn::from_js_host_call_generic(global, || {
        JsScope::of(global, |cx| {
            (
                js_AbortController::constructor(&cx.heap).to_js(),
                js_AbortSignal::constructor(&cx.heap).to_js(),
            )
        })
    })?;
    for (name, value) in [
        ("AbortSignal", signal),
        ("AbortController", controller),
        ("default", controller),
    ] {
        let name = EncodedSlice::latin1(name.as_bytes());
        Bun__JSObject__defineNonConfigurable(global, controller, &name, value);
    }

    let exports = JSValue::create_empty_object(global, 4);
    exports.put(global, b"default", controller);
    exports.put(global, b"AbortSignal", signal);
    exports.put(global, b"AbortController", controller);
    exports.put(global, b"__esModule", JSValue::TRUE);
    Ok(exports)
}

/// `abort-controller`, as https://github.com/mysticatea/abort-controller exports it: the constructor,
/// which has the three names on it too.
#[unsafe(no_mangle)]
extern "C" fn Bun__NativeModule__abortController(global: &JSGlobalObject) -> JSValue {
    host_fn::to_js_host_call(global, || create_abort_controller(global))
}

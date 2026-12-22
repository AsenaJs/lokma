//! What mock functions need from the engine and `bun_jsc` does not have.
//!
//! JavaScriptCore defines these in `src/jsc/bindings/JSMockFunction.cpp`, quickjs in `src/quickjs/glue/test_mock.c`.
//! A property key is a string or a symbol, as `to_property_key` gives it.

use bun_core::String as BunString;
use bun_jsc::{self as jsc, JSGlobalObject, JSValue, JsResult};

/// The bits of a property's attributes. Other bits are the engine's and go back to it as they came.
pub(super) const READ_ONLY: u32 = 1 << 1;
pub(super) const DONT_ENUM: u32 = 1 << 2;
pub(super) const DONT_DELETE: u32 = 1 << 3;
pub(super) const ACCESSOR: u32 = 1 << 4;

/// What `lookup` says about a property that the object or its prototypes have.
pub(super) const HAS: u8 = 1 << 0;
pub(super) const OWN: u8 = 1 << 1;
/// The property has a value, and no getter or setter.
pub(super) const DATA: u8 = 1 << 2;

const DESCRIPTOR_DATA: u32 = 1 << 0;
const DESCRIPTOR_ACCESSOR: u32 = 1 << 1;

#[repr(C)]
#[derive(Copy, Clone)]
pub(super) struct Descriptor {
    kind: u32,
    pub(super) attributes: u32,
    pub(super) value: JSValue,
    pub(super) getter: JSValue,
    pub(super) setter: JSValue,
}

impl Descriptor {
    fn empty() -> Self {
        Self { kind: 0, attributes: 0, value: JSValue::UNDEFINED, getter: JSValue::UNDEFINED, setter: JSValue::UNDEFINED }
    }

    /// A writable, enumerable and configurable data property.
    pub(super) fn data(value: JSValue) -> Self {
        Self { kind: DESCRIPTOR_DATA, value, ..Self::empty() }
    }

    pub(super) fn from_parts(attributes: u32, value: JSValue, getter: JSValue, setter: JSValue) -> Self {
        let kind = if attributes & ACCESSOR != 0 { DESCRIPTOR_ACCESSOR } else { DESCRIPTOR_DATA };
        Self { kind, attributes, value, getter, setter }
    }

    pub(super) fn is_data(&self) -> bool {
        self.kind == DESCRIPTOR_DATA
    }

    pub(super) fn is_accessor(&self) -> bool {
        self.kind == DESCRIPTOR_ACCESSOR
    }
}

#[repr(u8)]
#[derive(Copy, Clone)]
pub(super) enum Intrinsic {
    ObjectPrototype = 0,
    FunctionPrototype = 1,
    RegExpPrototype = 2,
    ToStringTagSymbol = 3,
    DisposeSymbol = 4,
}

pub(super) const SCRIPT_VISIBLE_FUNCTION: u8 = 1;

pub(super) const ARRAY: u8 = 1;
pub(super) const OBJECT: u8 = 2;
pub(super) const MODULE: u8 = 3;
pub(super) const FUNCTION: u8 = 4;

unsafe extern "C" {
    safe fn JSMock__realm(global: &JSGlobalObject) -> JSValue;
    safe fn JSMock__setRealm(global: &JSGlobalObject, realm: JSValue, function_prototype: JSValue, state_prototype: JSValue);
    safe fn JSMock__createFunction(global: &JSGlobalObject, state: JSValue) -> JSValue;
    safe fn JSMock__stateOf(value: JSValue) -> JSValue;
    safe fn JSMock__setName(global: &JSGlobalObject, function: JSValue, name: JSValue);
    safe fn JSMock__createObject(global: &JSGlobalObject, prototype: JSValue) -> JSValue;
    safe fn JSMock__strictThis(global: &JSGlobalObject, this_value: JSValue) -> JSValue;
    safe fn JSMock__toPropertyKey(global: &JSGlobalObject, value: JSValue) -> JSValue;
    safe fn JSMock__get(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JSValue;
    safe fn JSMock__put(global: &JSGlobalObject, object: JSValue, key: JSValue, value: JSValue, is_strict: bool);
    safe fn JSMock__hasProperty(global: &JSGlobalObject, object: JSValue, key: JSValue) -> bool;
    safe fn JSMock__getOwnValue(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JSValue;
    safe fn JSMock__ownKeys(global: &JSGlobalObject, object: JSValue) -> JSValue;
    safe fn JSMock__getOwnPropertyDescriptor(global: &JSGlobalObject, object: JSValue, key: JSValue, out: &mut Descriptor) -> bool;
    safe fn JSMock__defineOwnProperty(global: &JSGlobalObject, object: JSValue, key: JSValue, descriptor: &Descriptor);
    safe fn JSMock__deleteProperty(global: &JSGlobalObject, object: JSValue, key: JSValue);
    safe fn JSMock__getOwnPropertyStorage(global: &JSGlobalObject, object: JSValue, key: JSValue, attributes: &mut u32) -> JSValue;
    safe fn JSMock__putOwnPropertyStorage(
        global: &JSGlobalObject,
        object: JSValue,
        key: JSValue,
        storage: JSValue,
        attributes: u32,
        is_opaque: bool,
    );
    safe fn JSMock__createAccessor(global: &JSGlobalObject, getter: JSValue, setter: JSValue) -> JSValue;
    safe fn JSMock__accessorContains(accessor: JSValue, value: JSValue, as_getter: bool) -> bool;
    safe fn JSMock__removeOwnProperty(global: &JSGlobalObject, object: JSValue, key: JSValue, is_opaque: bool);
    safe fn JSMock__setArrayLength(global: &JSGlobalObject, array: JSValue, length: u32);
    safe fn JSMock__intrinsic(global: &JSGlobalObject, which: u8) -> JSValue;
    safe fn JSMock__setPrototype(global: &JSGlobalObject, object: JSValue, prototype: JSValue);
    safe fn JSMock__functionKind(value: JSValue) -> u8;
    safe fn JSMock__intrinsicName(global: &JSGlobalObject, function: JSValue) -> JSValue;
    safe fn JSMock__isPlainFunction(value: JSValue) -> bool;
    fn JSMock__construct(
        global: &JSGlobalObject,
        constructor: JSValue,
        arguments: *const JSValue,
        count: usize,
        new_target: JSValue,
    ) -> JSValue;
    safe fn JSMock__spyTarget(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JSValue;
    safe fn JSMock__materializeGetter(global: &JSGlobalObject, object: JSValue, key: JSValue);
    safe fn JSMock__lookupProperty(
        global: &JSGlobalObject,
        object: JSValue,
        key: JSValue,
        attributes: &mut u32,
        value: &mut JSValue,
    ) -> u8;
    safe fn JSMock__isOpaqueProperty(global: &JSGlobalObject, object: JSValue, key: JSValue) -> bool;
    safe fn JSMock__checkSpyIsAllowed(global: &JSGlobalObject, object: JSValue, key: JSValue);
    safe fn JSMock__isModuleNamespace(value: JSValue) -> bool;
    safe fn JSMock__replaceExport(global: &JSGlobalObject, object: JSValue, key: JSValue, value: JSValue) -> bool;
    safe fn JSMock__restoreExport(global: &JSGlobalObject, object: JSValue, key: JSValue, original: JSValue);
    safe fn JSMock__canRedefine(global: &JSGlobalObject, object: JSValue, key: JSValue) -> bool;
    safe fn JSMock__automockKind(global: &JSGlobalObject, value: JSValue) -> u8;
    safe fn JSMock__resolvedPromise(global: &JSGlobalObject, value: JSValue) -> JSValue;
    safe fn JSMock__promiseResult(global: &JSGlobalObject, promise: JSValue) -> JSValue;
    safe fn JSMock__processEnv(global: &JSGlobalObject) -> JSValue;
    safe fn JSMock__setOverridenDateNow(global: &JSGlobalObject, milliseconds: f64);
    safe fn JSMock__getCurrentUnixTimeMs() -> f64;
    safe fn JSMock__isModuleMockWaitingForFactory(global: &JSGlobalObject, key: JSValue) -> bool;
    safe fn JSMock__reactAheadOfProgram(global: &JSGlobalObject, import: JSValue, promise: JSValue, did_settle: JSValue) -> bool;
}

/// For a call that returns the empty value without having thrown when there is nothing.
fn optional(global: &JSGlobalObject, call: impl FnOnce() -> JSValue) -> JsResult<Option<JSValue>> {
    let value = jsc::call_check_slow(global, call)?;
    Ok((!value.is_empty()).then_some(value))
}

pub(super) fn realm(global: &JSGlobalObject) -> Option<JSValue> {
    let realm = JSMock__realm(global);
    (!realm.is_empty()).then_some(realm)
}

pub(super) fn set_realm(global: &JSGlobalObject, realm: JSValue, function_prototype: JSValue, state_prototype: JSValue) {
    JSMock__setRealm(global, realm, function_prototype, state_prototype);
}

/// A function that can be called and constructed. Both run the Rust code of `calls.rs`.
pub(super) fn create_function(global: &JSGlobalObject, state: JSValue) -> JsResult<JSValue> {
    jsc::from_js_host_call(global, || JSMock__createFunction(global, state))
}

/// The state of a mock function, for any other value `None`.
pub(super) fn state_of(value: JSValue) -> Option<JSValue> {
    let state = JSMock__stateOf(value);
    (!state.is_empty()).then_some(state)
}

/// Sets the `name` property, and the name that the source text of the function shows.
pub(super) fn set_name(global: &JSGlobalObject, function: JSValue, name: JSValue) -> JsResult<()> {
    jsc::call_check_slow(global, || JSMock__setName(global, function, name))
}

pub(super) fn create_object(global: &JSGlobalObject, prototype: JSValue) -> JsResult<JSValue> {
    jsc::from_js_host_call(global, || JSMock__createObject(global, prototype))
}

/// `this` as strict code sees it: a scope object is `undefined`.
pub(crate) fn strict_this(global: &JSGlobalObject, this_value: JSValue) -> JSValue {
    JSMock__strictThis(global, this_value)
}

#[cold]
pub(super) fn throw_invalid_this(global: &JSGlobalObject, this_value: JSValue) -> jsc::JsError {
    let this_value = strict_this(global, this_value);
    if this_value.is_undefined() {
        return global
            .err(jsc::ErrorCode::INVALID_THIS, format_args!("Expected this to be instanceof Mock"))
            .throw();
    }
    match JSGlobalObject::determine_specific_type(global, this_value) {
        Ok(received) => global
            .err(
                jsc::ErrorCode::INVALID_THIS,
                format_args!("Expected this to be instanceof Mock, but received {received}"),
            )
            .throw(),
        Err(error) => error,
    }
}

pub(super) fn to_property_key(global: &JSGlobalObject, value: JSValue) -> JsResult<JSValue> {
    jsc::from_js_host_call(global, || JSMock__toPropertyKey(global, value))
}

/// `object[key]`
pub(super) fn get(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<JSValue> {
    jsc::from_js_host_call(global, || JSMock__get(global, object, key))
}

/// `object[key] = value`, as strict code does it or not.
pub(super) fn put(global: &JSGlobalObject, object: JSValue, key: JSValue, value: JSValue, is_strict: bool) -> JsResult<()> {
    jsc::call_check_slow(global, || JSMock__put(global, object, key, value, is_strict))
}

/// `key in object`
pub(super) fn has_property(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<bool> {
    jsc::call_check_slow(global, || JSMock__hasProperty(global, object, key))
}

pub(super) fn get_own_value(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<Option<JSValue>> {
    optional(global, || JSMock__getOwnValue(global, object, key))
}

/// The own string and symbol keys in a new array, the keys that are not enumerable included.
pub(super) fn own_keys(global: &JSGlobalObject, object: JSValue) -> JsResult<JSValue> {
    jsc::from_js_host_call(global, || JSMock__ownKeys(global, object))
}

pub(super) fn own_descriptor(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<Option<Descriptor>> {
    let mut descriptor = Descriptor::empty();
    let found = jsc::call_check_slow(global, || JSMock__getOwnPropertyDescriptor(global, object, key, &mut descriptor))?;
    Ok(found.then_some(descriptor))
}

/// `[[DefineOwnProperty]]`, which throws if it is refused.
pub(super) fn define_own(global: &JSGlobalObject, object: JSValue, key: JSValue, descriptor: &Descriptor) -> JsResult<()> {
    jsc::call_check_slow(global, || JSMock__defineOwnProperty(global, object, key, descriptor))
}

pub(super) fn delete(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<()> {
    jsc::call_check_slow(global, || JSMock__deleteProperty(global, object, key))
}

/// A data property's value or an accessor's cell, exactly as the object holds it, with the attributes.
pub(super) fn own_storage(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<(Option<JSValue>, u32)> {
    let mut attributes = 0;
    let storage = optional(global, || JSMock__getOwnPropertyStorage(global, object, key, &mut attributes))?;
    Ok((storage, attributes))
}

/// Writes the property whatever its attributes were. An opaque object is asked through `[[DefineOwnProperty]]`.
pub(super) fn put_storage(
    global: &JSGlobalObject,
    object: JSValue,
    key: JSValue,
    storage: JSValue,
    attributes: u32,
    is_opaque: bool,
) -> JsResult<()> {
    jsc::call_check_slow(global, || JSMock__putOwnPropertyStorage(global, object, key, storage, attributes, is_opaque))
}

pub(super) fn create_accessor(global: &JSGlobalObject, getter: JSValue, setter: JSValue) -> JsResult<JSValue> {
    jsc::from_js_host_call(global, || JSMock__createAccessor(global, getter, setter))
}

/// Whether `accessor` is an accessor cell and `value` is its getter, or unless `as_getter` its setter.
pub(super) fn accessor_contains(accessor: JSValue, value: JSValue, as_getter: bool) -> bool {
    JSMock__accessorContains(accessor, value, as_getter)
}

pub(super) fn remove_own(global: &JSGlobalObject, object: JSValue, key: JSValue, is_opaque: bool) -> JsResult<()> {
    jsc::call_check_slow(global, || JSMock__removeOwnProperty(global, object, key, is_opaque))
}

pub(super) fn set_array_length(global: &JSGlobalObject, array: JSValue, length: u32) -> JsResult<()> {
    jsc::call_check_slow(global, || JSMock__setArrayLength(global, array, length))
}

pub(super) fn intrinsic(global: &JSGlobalObject, which: Intrinsic) -> JSValue {
    JSMock__intrinsic(global, which as u8)
}

/// `Object.setPrototypeOf()`
pub(super) fn set_prototype(global: &JSGlobalObject, object: JSValue, prototype: JSValue) -> JsResult<()> {
    jsc::call_check_slow(global, || JSMock__setPrototype(global, object, prototype))
}

/// `SCRIPT_VISIBLE_FUNCTION` for a function that keeps its name and length as properties of its own, which mock
/// functions and constructors such as `Array` do not count as.
pub(super) fn function_kind(value: JSValue) -> u8 {
    JSMock__functionKind(value)
}

/// The name the engine has for a function, whatever its `name` property says. Empty text if it has none.
pub(super) fn intrinsic_name(global: &JSGlobalObject, function: JSValue) -> JsResult<JSValue> {
    jsc::from_js_host_call(global, || JSMock__intrinsicName(global, function))
}

/// A function of a script that is not a class. Jest calls it for `new` instead of constructing it.
pub(super) fn is_plain_function(value: JSValue) -> bool {
    JSMock__isPlainFunction(value)
}

/// `new constructor(..arguments)` with `new_target`. The engine reads the slice only during the call, and the
/// caller's frame holds its values.
pub(super) fn construct(
    global: &JSGlobalObject,
    constructor: JSValue,
    arguments: &[JSValue],
    new_target: JSValue,
) -> JsResult<JSValue> {
    jsc::from_js_host_call(global, || unsafe {
        JSMock__construct(global, constructor, arguments.as_ptr(), arguments.len(), new_target)
    })
}

/// The object whose property `spyOn` replaces: the sandbox of a `node:vm` context, `process.env` for
/// `import.meta.env`, what holds the export of a module mock.
pub(super) fn spy_target(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<JSValue> {
    jsc::from_js_host_call(global, || JSMock__spyTarget(global, object, key))
}

/// Reads a lazy export of a built-in module once, so that it is a value from then on.
pub(super) fn materialize_getter(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<()> {
    jsc::call_check_slow(global, || JSMock__materializeGetter(global, object, key))
}

/// The value is there if the lookup gave it without running script.
pub(super) fn lookup(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<(u8, u32, Option<JSValue>)> {
    let mut attributes = 0;
    let mut value = JSValue::ZERO;
    let found = jsc::call_check_slow(global, || {
        JSMock__lookupProperty(global, object, key, &mut attributes, &mut value)
    })?;
    Ok((found, attributes, (!value.is_empty()).then_some(value)))
}

/// A proxy, or a `node:vm` global for a key of its sandbox: what is written there directly, script never sees.
pub(super) fn is_opaque_property(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<bool> {
    jsc::call_check_slow(global, || JSMock__isOpaqueProperty(global, object, key))
}

/// Throws for a property that a compiled executable cannot replace.
pub(super) fn check_spy_is_allowed(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<()> {
    jsc::call_check_slow(global, || JSMock__checkSpyIsAllowed(global, object, key))
}

pub(super) fn is_module_namespace(value: JSValue) -> bool {
    JSMock__isModuleNamespace(value)
}

/// Replaces an export in the module that declares it. `false` if `object` is no module namespace object.
pub(super) fn replace_export(global: &JSGlobalObject, object: JSValue, key: JSValue, value: JSValue) -> JsResult<bool> {
    jsc::call_check_slow(global, || JSMock__replaceExport(global, object, key, value))
}

pub(super) fn restore_export(global: &JSGlobalObject, object: JSValue, key: JSValue, original: JSValue) -> JsResult<()> {
    jsc::call_check_slow(global, || JSMock__restoreExport(global, object, key, original))
}

/// Whether the property that `object` holds under `key` can be replaced by an accessor.
pub(super) fn can_redefine(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<bool> {
    jsc::call_check_slow(global, || JSMock__canRedefine(global, object, key))
}

pub(super) fn automock_kind(global: &JSGlobalObject, value: JSValue) -> JsResult<u8> {
    jsc::call_check_slow(global, || JSMock__automockKind(global, value))
}

/// `Promise.resolve(value)`: a promise comes back as it is, and a thenable is followed.
pub(super) fn resolved_promise(global: &JSGlobalObject, value: JSValue) -> JsResult<JSValue> {
    jsc::from_js_host_call(global, || JSMock__resolvedPromise(global, value))
}

/// What a settled promise holds. A rejection stays unhandled.
pub(super) fn promise_result(global: &JSGlobalObject, promise: JSValue) -> JSValue {
    JSMock__promiseResult(global, promise)
}

/// `process.env` of the real `process`, which tests replace with a copy.
pub(super) fn process_env(global: &JSGlobalObject) -> JsResult<JSValue> {
    jsc::from_js_host_call(global, || JSMock__processEnv(global))
}

/// What `Date.now()` answers. NaN ends the override.
pub(crate) fn set_overriden_date_now(global: &JSGlobalObject, milliseconds: f64) {
    JSMock__setOverridenDateNow(global, milliseconds);
}

/// The wall clock, whatever `Date.now()` is made to answer.
pub(crate) fn current_unix_time_ms() -> f64 {
    JSMock__getCurrentUnixTimeMs()
}

pub(super) fn is_module_mock_waiting_for_factory(global: &JSGlobalObject, key: &BunString) -> JsResult<bool> {
    use bun_jsc::StringJsc as _;
    let key = key.to_js(global)?;
    jsc::call_check_slow(global, || JSMock__isModuleMockWaitingForFactory(global, key))
}

/// Compiled code waits for the promise of an `import()` itself: react to it ahead of the program. `false` where the
/// ordinary way is right.
pub(super) fn react_ahead_of_program(
    global: &JSGlobalObject,
    import: JSValue,
    promise: JSValue,
    did_settle: JSValue,
) -> JsResult<bool> {
    jsc::call_check_slow(global, || JSMock__reactAheadOfProgram(global, import, promise, did_settle))
}

//! `mock()`, the two prototypes and what is on them.

use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_jsc::{JSFunction, JSGlobalObject, JSHostFn, JSPromise, JSValue, JsResult};

use super::calls::{self, ResultType, create_result};
use super::engine::{self, ACCESSOR, DONT_DELETE, DONT_ENUM, Intrinsic, READ_ONLY};
use super::realm::{self, List};
use super::state::{Implementation, JEST, Kind, Mock, SPY, VITEST, define, get, string};
use crate::generated_bindgen::mock as generated;

fn this_mock(cx: &mut JsScope<'_>, this_value: JsLocal<'_>) -> JsResult<Mock> {
    let this_value = this_value.to_js();
    Mock::of(this_value).ok_or_else(|| engine::throw_invalid_this(cx.global(), this_value))
}

fn function(global: &JSGlobalObject, name: &'static str, body: JSHostFn, length: u32) -> JSValue {
    JSFunction::create(global, name, body, length, Default::default())
}

fn define_getter(
    global: &JSGlobalObject,
    object: JSValue,
    name: &'static str,
    getter_name: &'static str,
    body: JSHostFn,
) -> JsResult<()> {
    let getter = function(global, getter_name, body, 0);
    let accessor = engine::create_accessor(global, getter, JSValue::UNDEFINED)?;
    define(global, object, name, accessor, ACCESSOR | DONT_DELETE | READ_ONLY)
}

/// The prototype of every mock function. It inherits from `Function.prototype`.
pub(super) fn create_function_prototype(global: &JSGlobalObject) -> JsResult<JSValue> {
    let prototype = engine::create_object(global, engine::intrinsic(global, Intrinsic::FunctionPrototype))?;
    define_getter(global, prototype, "mock", "mock", generated::Bun__Mock__mockGetter)?;
    define_getter(global, prototype, "_protoImpl", "_protoImpl", generated::Bun__Mock__protoImplGetter)?;

    let methods: [(&'static str, JSHostFn, u32); 18] = [
        ("getMockImplementation", generated::Bun__Mock__getMockImplementation, 0),
        ("getMockName", generated::Bun__Mock__getMockName, 0),
        ("mockClear", generated::Bun__Mock__mockClear, 0),
        ("mockReset", generated::Bun__Mock__mockReset, 0),
        ("mockRestore", generated::Bun__Mock__mockRestore, 0),
        ("mockImplementation", generated::Bun__Mock__mockImplementation, 1),
        ("mockImplementationOnce", generated::Bun__Mock__mockImplementationOnce, 1),
        ("withImplementation", generated::Bun__Mock__withImplementation, 1),
        ("mockName", generated::Bun__Mock__mockName, 1),
        ("mockReturnThis", generated::Bun__Mock__mockReturnThis, 1),
        ("mockReturnValue", generated::Bun__Mock__mockReturnValue, 1),
        ("mockReturnValueOnce", generated::Bun__Mock__mockReturnValueOnce, 1),
        ("mockResolvedValue", generated::Bun__Mock__mockResolvedValue, 1),
        ("mockResolvedValueOnce", generated::Bun__Mock__mockResolvedValueOnce, 1),
        ("mockRejectedValue", generated::Bun__Mock__mockRejectedValue, 1),
        ("mockRejectedValueOnce", generated::Bun__Mock__mockRejectedValueOnce, 1),
        ("mockThrow", generated::Bun__Mock__mockThrow, 1),
        ("mockThrowOnce", generated::Bun__Mock__mockThrowOnce, 1),
    ];
    let mut restore = JSValue::UNDEFINED;
    for (name, body, length) in methods {
        let method = function(global, name, body, length);
        define(global, prototype, name, method, DONT_DELETE | READ_ONLY)?;
        if name == "mockRestore" {
            restore = method;
        }
    }

    let tag = engine::intrinsic(global, Intrinsic::ToStringTagSymbol);
    engine::put_storage(global, prototype, tag, string(global, "Mock")?, DONT_ENUM | READ_ONLY, false)?;
    define(global, prototype, "_isMockFunction", JSValue::TRUE, 0)?;
    let dispose = engine::intrinsic(global, Intrinsic::DisposeSymbol);
    engine::put_storage(global, prototype, dispose, restore, DONT_ENUM, false)?;
    Ok(prototype)
}

/// The prototype of `fn.mock`, with what is computed from its arrays.
pub(super) fn create_state_prototype(global: &JSGlobalObject) -> JsResult<JSValue> {
    let prototype = JSValue::create_empty_object(global, 2);
    define_getter(global, prototype, "lastCall", "lastCall", generated::Bun__Mock__lastCallGetter)?;
    define_getter(global, prototype, "settledResults", "settledResults", generated::Bun__Mock__settledResultsGetter)?;
    Ok(prototype)
}

/// `value` is what `mock()`, `jest.fn()` or `vi.fn()` got.
fn create_from(global: &JSGlobalObject, value: JSValue, is_vitest: bool) -> JsResult<Mock> {
    if is_vitest && let Some(mock) = Mock::of(value) {
        return Ok(mock);
    }
    let mock = Mock::create(global, is_vitest)?;
    let name = string(global, if is_vitest { "Mock" } else { "mockConstructor" })?;
    if value.is_undefined() {
        mock.set_name(global, name)?;
    } else if value.is_callable() {
        wrap_function(global, mock, value, is_vitest.then_some(name))?;
    } else {
        mock.push_implementation(global, Kind::ReturnValue, value)?;
        mock.set_name(global, name)?;
    }
    Ok(mock)
}

pub(super) fn wrap_function(
    global: &JSGlobalObject,
    mock: Mock,
    function: JSValue,
    name: Option<JSValue>,
) -> JsResult<()> {
    match name {
        Some(name) => {
            mock.copy_length(global, function)?;
            mock.set_name(global, name)?;
        }
        None => mock.copy_name_and_length(global, function)?,
    }
    mock.copy_static_properties(global, function)?;
    if mock.has_trait(VITEST) {
        mock.set_initial_implementation(global, function)
    } else {
        mock.push_implementation(global, Kind::Call, function)
    }
}

pub(crate) fn js_mock_fn<'a>(cx: &mut JsScope<'a>, value: JsLocal<'a>) -> JsResult<JSValue> {
    Ok(create_from(cx.global(), value.to_js(), false)?.function())
}

pub(crate) fn jest_fn<'a>(cx: &mut JsScope<'a>, value: JsLocal<'a>) -> JsResult<JSValue> {
    let mock = create_from(cx.global(), value.to_js(), false)?;
    mock.add_trait(JEST);
    Ok(mock.function())
}

pub(crate) fn vitest_fn<'a>(cx: &mut JsScope<'a>, value: JsLocal<'a>) -> JsResult<JSValue> {
    Ok(create_from(cx.global(), value.to_js(), true)?.function())
}

pub(crate) fn is_mock_function<'a>(_: &mut JsScope<'a>, value: JsLocal<'a>) -> JsResult<JSValue> {
    Ok(JSValue::js_boolean(Mock::of(value.to_js()).is_some()))
}

pub(crate) fn mocked<'a>(_: &mut JsScope<'a>, value: JsLocal<'a>) -> JsResult<JSValue> {
    Ok(value.to_js())
}

pub(crate) fn mock_getter<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    let global = cx.global();
    let Some(mock) = Mock::of(this_value.to_js()) else {
        return Err(global.throw_type_error(format_args!("The Mock.mock getter can only be used on instances of Mock")));
    };
    realm::enter(global, mock, List::Called)?;
    if let Some(state) = mock.state_object() {
        return Ok(state);
    }
    calls::materialize_instances(global, mock)?;
    let prototype = realm::state_prototype(realm::of(global)?).unwrap_or(JSValue::UNDEFINED);
    let state = engine::create_object(global, prototype)?;
    for (name, array) in mock.recorded_arrays(global)? {
        define(global, state, name, array, DONT_DELETE | READ_ONLY)?;
    }
    mock.set_state_object(global, Some(state));
    Ok(state)
}

pub(crate) fn proto_impl_getter<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    let Some(mock) = Mock::of(this_value.to_js()) else {
        return Err(cx
            .global()
            .throw_type_error(format_args!("The Mock._protoImpl getter can only be used on instances of Mock")));
    };
    Ok(mock
        .implementation()
        .filter(|implementation| implementation.kind() == Kind::Call)
        .map_or(JSValue::UNDEFINED, Implementation::value))
}

pub(crate) fn get_mock_implementation<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    let mock = this_mock(cx, this_value)?;
    let global = cx.global();
    let mut implementation = mock.implementation();
    if let Some(once) = implementation.filter(|implementation| implementation.is_once()) {
        let is_returned_before_its_call =
            once.kind() == Kind::Call || (mock.has_trait(VITEST) && once.kind() != Kind::Nothing);
        if !is_returned_before_its_call {
            implementation = mock.fallback();
        }
    }
    let Some(implementation) = implementation.filter(|implementation| implementation.kind() != Kind::Nothing) else {
        return Ok(JSValue::UNDEFINED);
    };
    if implementation.kind() == Kind::Call {
        return Ok(implementation.value());
    }
    if let Some(shorthand) = implementation.shorthand() {
        return Ok(shorthand);
    }

    let body: JSHostFn = match implementation.kind() {
        Kind::ReturnThis => generated::Bun__Mock__returnThis,
        Kind::RejectedValue => generated::Bun__Mock__rejectWithThis,
        Kind::ThrowValue => generated::Bun__Mock__throwThis,
        _ => generated::Bun__Mock__returnBoundThis,
    };
    let mut shorthand = function(global, "", body, 0);
    if implementation.kind() != Kind::ReturnThis {
        shorthand = shorthand.bind(global, implementation.value(), &bun_core::String::static_("bound "), 0.0, &[])?;
    }
    implementation.set_shorthand(global, Some(shorthand));
    Ok(shorthand)
}

pub(crate) fn return_this<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    Ok(engine::strict_this(cx.global(), this_value.to_js()))
}

pub(crate) fn return_bound_this<'a>(_: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    Ok(this_value.to_js())
}

pub(crate) fn reject_with_this<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    Ok(JSPromise::rejected_promise(cx.global(), this_value.to_js()).to_js())
}

pub(crate) fn throw_this<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    Err(cx.global().throw_value(this_value.to_js()))
}

pub(crate) fn get_mock_name<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    let mock = this_mock(cx, this_value)?;
    let global = cx.global();
    let is_jest_or_vitest = mock.has_trait(VITEST | JEST);
    if !is_jest_or_vitest {
        return Ok(mock.name());
    }
    let mut name = mock.mock_name();
    if name.is_none() && mock.has_trait(VITEST) && mock.has_trait(SPY) {
        name = Some(mock.name());
    }
    if let Some(name) = name
        && !name.to_bun_string(global)?.is_empty()
    {
        return Ok(name);
    }
    string(global, if mock.has_trait(VITEST) { "vi.fn()" } else { "jest.fn()" })
}

pub(crate) fn mock_name<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>, value: JsLocal<'a>) -> JsResult<JSValue> {
    let mock = this_mock(cx, this_value)?;
    let global = cx.global();
    let value = value.to_js();
    let name = if mock.has_trait(VITEST) {
        value.is_string_literal().then_some(value)
    } else if value.to_boolean() {
        Some(value.to_js_string(global)?.to_js())
    } else {
        None
    };
    if let Some(name) = name {
        if mock.has_trait(VITEST | JEST) {
            realm::enter(global, mock, List::Configured)?;
            mock.set_mock_name(global, Some(name));
        } else {
            mock.set_name(global, name)?;
        }
    }
    Ok(mock.function())
}

pub(crate) fn mock_clear<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    let mock = this_mock(cx, this_value)?;
    mock.clear(cx.global())?;
    Ok(mock.function())
}

pub(crate) fn mock_reset<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    let mock = this_mock(cx, this_value)?;
    let global = cx.global();
    mock.clear(global)?;
    mock.reset_configuration(global)?;
    Ok(mock.function())
}

pub(crate) fn mock_restore<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    let mock = this_mock(cx, this_value)?;
    mock.clear_spy(cx.global(), true)?;
    Ok(mock.function())
}

fn push<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    once: bool,
    entry: impl FnOnce(&JSGlobalObject) -> JsResult<(Kind, JSValue)>,
) -> JsResult<JSValue> {
    let mock = this_mock(cx, this_value)?;
    let global = cx.global();
    let (kind, value) = entry(global)?;
    if once {
        mock.push_implementation_once(global, kind, value)?;
    } else {
        mock.push_implementation(global, kind, value)?;
    }
    Ok(mock.function())
}

/// Jest takes a truthy value that cannot be called, and a call throws then. A falsy one makes calls return
/// undefined.
fn implementation_entry(value: JSValue) -> (Kind, JSValue) {
    if value.to_boolean() { (Kind::Call, value) } else { (Kind::Nothing, JSValue::UNDEFINED) }
}

fn resolved(global: &JSGlobalObject, value: JSValue) -> JsResult<(Kind, JSValue)> {
    Ok((Kind::ReturnValue, engine::resolved_promise(global, value)?))
}

pub(crate) fn mock_implementation<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    push(cx, this_value, false, |_| Ok(implementation_entry(value.to_js())))
}

pub(crate) fn mock_implementation_once<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    push(cx, this_value, true, |_| Ok(implementation_entry(value.to_js())))
}

pub(crate) fn mock_return_this<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    push(cx, this_value, false, |_| Ok((Kind::ReturnThis, JSValue::UNDEFINED)))
}

pub(crate) fn mock_return_value<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    push(cx, this_value, false, |_| Ok((Kind::ReturnValue, value.to_js())))
}

pub(crate) fn mock_return_value_once<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    push(cx, this_value, true, |_| Ok((Kind::ReturnValue, value.to_js())))
}

pub(crate) fn mock_resolved_value<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    push(cx, this_value, false, |global| resolved(global, value.to_js()))
}

pub(crate) fn mock_resolved_value_once<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    push(cx, this_value, true, |global| resolved(global, value.to_js()))
}

pub(crate) fn mock_rejected_value<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    push(cx, this_value, false, |_| Ok((Kind::RejectedValue, value.to_js())))
}

pub(crate) fn mock_rejected_value_once<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    push(cx, this_value, true, |_| Ok((Kind::RejectedValue, value.to_js())))
}

pub(crate) fn mock_throw<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>, value: JsLocal<'a>) -> JsResult<JSValue> {
    push(cx, this_value, false, |_| Ok((Kind::ThrowValue, value.to_js())))
}

pub(crate) fn mock_throw_once<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    push(cx, this_value, true, |_| Ok((Kind::ThrowValue, value.to_js())))
}

/// What `withImplementation()` keeps while a promise is pending: the mock and the three ends of its queue.
fn saved_queue(global: &JSGlobalObject, mock: Mock) -> JsResult<JSValue> {
    let saved = [
        mock.0,
        mock.implementation_field().unwrap_or(JSValue::UNDEFINED),
        mock.tail_field().unwrap_or(JSValue::UNDEFINED),
        mock.fallback_field().unwrap_or(JSValue::UNDEFINED),
    ];
    JSValue::create_array_from_slice(global, &saved)
}

fn restore_queue(global: &JSGlobalObject, saved: JSValue) -> JsResult<()> {
    let entry = |index: u32| -> JsResult<Option<JSValue>> {
        let value = saved.get_index(global, index)?;
        Ok((!value.is_undefined()).then_some(value))
    };
    let Some(mock) = entry(0)? else {
        return Ok(());
    };
    Mock(mock).set_implementations(global, entry(1)?, entry(2)?, entry(3)?)
}

pub(crate) fn with_implementation<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    implementation: JsLocal<'a>,
    callback: JsLocal<'a>,
) -> JsResult<JSValue> {
    let mock = this_mock(cx, this_value)?;
    let global = cx.global();
    let callback = callback.to_js();
    if !callback.is_callable() {
        return Err(global.throw_type_error(format_args!("Expected mock implementation to be callable")));
    }

    let saved = saved_queue(global, mock)?;
    let temporary = Implementation::new(global, Kind::Call, implementation.to_js(), false);
    mock.set_implementations(global, Some(temporary.0), None, None)?;

    let returned = callback.call(global, JSValue::UNDEFINED, &[])?;
    if returned.as_any_promise().is_some() {
        returned.then_with_value(
            global,
            saved,
            generated::Bun__Mock__withImplementationCleanup,
            generated::Bun__Mock__withImplementationCleanup,
        );
        return Ok(returned);
    }

    restore_queue(global, saved)?;
    Ok(if mock.has_trait(VITEST) { mock.function() } else { JSValue::UNDEFINED })
}

pub(crate) fn with_implementation_cleanup<'a>(
    cx: &mut JsScope<'a>,
    _settled: JsLocal<'a>,
    context: JsLocal<'a>,
) -> JsResult<JSValue> {
    restore_queue(cx.global(), context.to_js())?;
    Ok(JSValue::UNDEFINED)
}

pub(crate) fn last_call_getter<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    let global = cx.global();
    let this_value = engine::strict_this(global, this_value.to_js());
    if !this_value.is_object() {
        return Ok(JSValue::UNDEFINED);
    }
    let calls = get(global, this_value, "calls")?;
    if calls.is_array() {
        let length = calls.get_length(global)?;
        if length > 0 {
            return calls.get_index(global, (length - 1) as u32);
        }
    }
    Ok(JSValue::UNDEFINED)
}

fn settled(global: &JSGlobalObject, result: JSValue) -> JsResult<JSValue> {
    let mut kind = JSValue::UNDEFINED;
    let mut value = JSValue::UNDEFINED;
    if result.is_object() {
        kind = get(global, result, "type")?;
        value = get(global, result, "value")?;
    }

    let did = |wanted: ResultType| -> JsResult<bool> {
        if !kind.is_string_literal() {
            return Ok(false);
        }
        kind.is_strict_equal(string(global, wanted.name())?, global)
    };
    if did(ResultType::Throw)? {
        return create_result(global, "rejected", value);
    }
    if !did(ResultType::Return)? {
        return create_result(global, ResultType::Incomplete.name(), JSValue::UNDEFINED);
    }
    let Some(promise) = value.as_any_promise() else {
        return create_result(global, "fulfilled", value);
    };
    match promise.status() {
        bun_jsc::PromiseStatus::Pending => {
            create_result(global, ResultType::Incomplete.name(), JSValue::UNDEFINED)
        }
        bun_jsc::PromiseStatus::Fulfilled => create_result(global, "fulfilled", engine::promise_result(global, value)),
        bun_jsc::PromiseStatus::Rejected => create_result(global, "rejected", engine::promise_result(global, value)),
    }
}

/// Above this length only the indices that the array has are visited, because it may have few of them.
const DENSE_LENGTH: u64 = 1 << 16;

/// The indices below `length` to visit: all of them, or for a long array those that it has.
pub(super) fn for_each_index(
    global: &JSGlobalObject,
    array: JSValue,
    length: u64,
    mut apply: impl FnMut(u32) -> JsResult<()>,
) -> JsResult<()> {
    if length <= DENSE_LENGTH {
        for index in 0..length as u32 {
            apply(index)?;
        }
        return Ok(());
    }
    let keys = engine::own_keys(global, array)?;
    for index in 0..keys.get_length(global)? {
        let key = keys.get_index(global, index as u32)?;
        if !key.is_string() {
            continue;
        }
        let key = key.to_bun_string(global)?.to_owned_slice();
        if let Some(index) = array_index(&key)
            && u64::from(index) < length
        {
            apply(index)?;
        }
    }
    Ok(())
}

/// The index that a property key spells, if it is one in canonical form.
fn array_index(key: &[u8]) -> Option<u32> {
    if key.is_empty() || (key.len() > 1 && key[0] == b'0') || !key.iter().all(u8::is_ascii_digit) {
        return None;
    }
    core::str::from_utf8(key).ok()?.parse::<u32>().ok().filter(|index| *index != u32::MAX)
}

pub(crate) fn settled_results_getter<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    let global = cx.global();
    let this_value = engine::strict_this(global, this_value.to_js());
    if !this_value.is_object() {
        return Ok(JSValue::UNDEFINED);
    }
    let results = get(global, this_value, "results")?;
    if !results.is_array() {
        return Ok(JSValue::UNDEFINED);
    }
    let length = results.get_length(global)?;
    let settled_results = JSValue::create_empty_array(global, 0)?;
    for_each_index(global, results, length, |index| {
        let result = results.get_index(global, index)?;
        settled_results.put_index(global, index, settled(global, result)?)
    })?;
    engine::set_array_length(global, settled_results, length as u32)?;
    Ok(settled_results)
}

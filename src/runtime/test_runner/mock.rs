//! Mock functions of `bun:test`: `mock()`, `jest.fn()`, `vi.fn()`, `spyOn()` and the helpers of `vi`.
//!
//! The engine supplies the function object that can be called and constructed, and raw access to properties
//! (`mock/engine.rs`). Everything a mock does is here.

use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_jsc::{JSFunction, JSGlobalObject, JSHostFn, JSValue, JsResult};

use crate::generated_bindgen::mock as generated;

#[path = "mock/automock.rs"]
mod automock;
#[path = "mock/calls.rs"]
mod calls;
#[path = "mock/engine.rs"]
mod engine;
#[path = "mock/globals.rs"]
mod globals;
#[path = "mock/methods.rs"]
mod methods;
#[path = "mock/realm.rs"]
pub(crate) mod realm;
#[path = "mock/spy.rs"]
mod spy;
#[path = "mock/state.rs"]
pub(crate) mod state;

pub(crate) use automock::js_mock_object;
pub(crate) use engine::{current_unix_time_ms, set_overriden_date_now, strict_this};
pub(crate) use globals::{
    dynamic_import_did_settle, dynamic_import_settled, forget_dynamic_imports, fulfill_unless_importing,
    js_unstub_all_envs, js_unstub_all_globals, stub_env, stub_global, stub_what_preload_stubbed, unstub_all_envs,
    unstub_all_globals,
};
pub(crate) use methods::{
    get_mock_implementation, get_mock_name, is_mock_function, jest_fn, js_mock_fn, last_call_getter, mock_clear,
    mock_getter, mock_implementation, mock_implementation_once, mock_name, mock_rejected_value,
    mock_rejected_value_once, mock_reset, mock_resolved_value, mock_resolved_value_once, mock_restore,
    mock_return_this, mock_return_value, mock_return_value_once, mock_throw, mock_throw_once, mocked,
    proto_impl_getter, reject_with_this, return_bound_this, return_this, settled_results_getter, throw_this,
    vitest_fn, with_implementation, with_implementation_cleanup,
};
pub(crate) use realm::{clear_all, did_finish_test_file, reset_all, restore_all, will_run_test};
pub(crate) use spy::{is_restored_spy, jest_spy_on, js_spy_on, vitest_spy_on};

use state::Mock;

/// The arguments that the engine's function got.
///
/// # Safety
///
/// `arguments` points at `count` values that the caller's frame holds, or `count` is 0.
unsafe fn arguments_of<'a>(arguments: *const JSValue, count: usize) -> &'a [JSValue] {
    if count == 0 {
        return &[];
    }
    unsafe { core::slice::from_raw_parts(arguments, count) }
}

/// A call of a mock function. `state` is what the function was made with.
///
/// # Safety
///
/// As for `arguments_of`.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__Mock__call(
    global: &JSGlobalObject,
    state: JSValue,
    this_value: JSValue,
    arguments: *const JSValue,
    count: usize,
) -> JSValue {
    let arguments = unsafe { arguments_of(arguments, count) };
    bun_jsc::to_js_host_call(global, || calls::call(global, Mock(state), this_value, arguments))
}

/// A `new` of a mock function.
///
/// # Safety
///
/// As for `arguments_of`.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__Mock__construct(
    global: &JSGlobalObject,
    state: JSValue,
    new_target: JSValue,
    arguments: *const JSValue,
    count: usize,
) -> JSValue {
    let arguments = unsafe { arguments_of(arguments, count) };
    bun_jsc::to_js_host_call(global, || calls::construct(global, Mock(state), new_target, arguments))
}

/// `mock.calls` for the matchers: `undefined` for what is no mock function.
pub(crate) fn calls_of(global: &JSGlobalObject, value: JSValue) -> JsResult<JSValue> {
    match Mock::of(value) {
        Some(mock) => match mock.calls() {
            Some(calls) => Ok(calls),
            None => JSValue::create_empty_array(global, 0),
        },
        None => Ok(JSValue::UNDEFINED),
    }
}

/// `mock.results` for the matchers: `undefined` for what is no mock function.
pub(crate) fn returns_of(global: &JSGlobalObject, value: JSValue) -> JsResult<JSValue> {
    match Mock::of(value) {
        Some(mock) => match mock.results() {
            Some(results) => Ok(results),
            None => JSValue::create_empty_array(global, 0),
        },
        None => Ok(JSValue::UNDEFINED),
    }
}

fn after_all<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    reset: fn(&JSGlobalObject) -> JsResult<()>,
) -> JsResult<JSValue> {
    let global = cx.global();
    reset(global)?;
    Ok(strict_this(global, this_value.to_js()))
}

pub(crate) fn js_restore_all_mocks<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    after_all(cx, this_value, restore_all)
}

pub(crate) fn js_clear_all_mocks<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    after_all(cx, this_value, clear_all)
}

pub(crate) fn js_reset_all_mocks<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    after_all(cx, this_value, reset_all)
}

pub(crate) fn js_now(cx: &mut JsScope<'_>) -> JsResult<JSValue> {
    Ok(JSValue::js_number(bun_jsc::cpp::JSC__JSGlobalObject__jsDateNow(cx.global())))
}

/// The largest distance from the epoch that a `Date` can hold, in milliseconds.
const MAXIMUM_TIME: f64 = 8.64e15;

fn refuse_time(global: &JSGlobalObject, received: core::fmt::Arguments<'_>) -> bun_jsc::JsError {
    global
        .err(
            bun_jsc::ErrorCode::INVALID_ARG_TYPE,
            format_args!("setSystemTime() expects a finite number, a Date or a date string. Received {received}"),
        )
        .throw()
}

/// NaN, which an omitted argument or an invalid `Date` gives, ends the override. Every other timestamp, 0 and
/// those before the epoch included, sets it, and the fake timers tick from it.
pub(crate) fn js_set_system_time<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    let global = cx.global();
    let value = value.to_js();
    let milliseconds = if value.is_date() {
        value.get_unix_timestamp()
    } else if value.is_string_literal() {
        let text = value.to_bun_string(global)?;
        let parsed = bun_jsc::bun_string_jsc::parse_date(&text, global)?;
        let parsed = if parsed.abs() <= MAXIMUM_TIME { parsed.trunc() } else { f64::NAN };
        if parsed.is_nan() {
            return Err(refuse_time(global, format_args!("\"{text}\"")));
        }
        parsed
    } else {
        value.get_number().unwrap_or(f64::NAN)
    };
    if milliseconds.is_infinite() {
        return Err(refuse_time(global, format_args!("{}Infinity", if milliseconds > 0.0 { "" } else { "-" })));
    }
    set_overriden_date_now(global, milliseconds);
    super::timers::fake_timers::set_system_time(global, milliseconds);
    Ok(strict_this(global, this_value.to_js()))
}

fn function(global: &JSGlobalObject, name: &'static str, body: JSHostFn, length: u32) -> JSValue {
    JSFunction::create(global, name, body, length, Default::default())
}

/// What `jest` and `vi` have beyond what `bun:test` itself puts on them.
pub(crate) fn put_utilities(global: &JSGlobalObject, jest: JSValue, vi: JSValue) {
    let is_mock_function = function(global, "isMockFunction", generated::Bun__Mock__isMockFunction, 1);
    jest.put(global, b"isMockFunction", is_mock_function);
    vi.put(global, b"isMockFunction", is_mock_function);
    let mocked = function(global, "mocked", generated::Bun__Mock__mocked, 1);
    jest.put(global, b"mocked", mocked);
    vi.put(global, b"mocked", mocked);
    vi.put(global, b"mockObject", function(global, "mockObject", generated::Bun__Mock__jsMockObject, 1));
    vi.put(global, b"fn", function(global, "fn", generated::Bun__Mock__vitestFn, 1));
    vi.put(global, b"spyOn", function(global, "spyOn", generated::Bun__Mock__vitestSpyOn, 2));
    jest.put(global, b"fn", function(global, "fn", generated::Bun__Mock__jestFn, 1));
    jest.put(global, b"spyOn", function(global, "spyOn", generated::Bun__Mock__jestSpyOn, 2));
}

/// `vi.stubEnv()` and its neighbours.
pub(crate) fn put_vi_globals(global: &JSGlobalObject, vi: JSValue) {
    let functions: [(&'static str, u32, JSHostFn); 5] = [
        ("stubEnv", 2, generated::Bun__ViUtils__stubEnv),
        ("unstubAllEnvs", 0, generated::Bun__ViUtils__jsUnstubAllEnvs),
        ("stubGlobal", 2, generated::Bun__ViUtils__stubGlobal),
        ("unstubAllGlobals", 0, generated::Bun__ViUtils__jsUnstubAllGlobals),
        ("dynamicImportSettled", 0, generated::Bun__ViUtils__dynamicImportSettled),
    ];
    for (name, length, body) in functions {
        vi.put(global, name.as_bytes(), function(global, name, body, length));
    }
}

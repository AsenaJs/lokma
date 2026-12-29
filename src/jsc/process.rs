//! `process`: its events, its warnings, its end and its ticks.
//!
//! What JavaScript finds on the object is in the table of `BunProcess.cpp`.

use core::cell::Cell;
use core::ffi::c_int;

use bun_core::{EncodedSlice, String as BunString};

use crate::bindgen::{self, Callable, JsHeap, JsLocal, JsPayload as _, JsScope, JsWrapper, Maybe};
use crate::diagnostics_channel::{self, DiagnosticsHook};
use crate::generated_bindgen::process::js_ProcessState as js;
use crate::js_function::{CreateJSFunctionOptions, ImplementationVisibility};
use crate::process_signals;
use crate::task::report_error_or_terminate;
use crate::{
    EncodedSliceJsc as _, ErrorCode, JSArray, JSFunction, JSGlobalObject, JSHostFn, JSObject,
    JSString, JSValue, JsError, JsResult, StringJsc as _,
};

#[derive(Default)]
pub struct ProcessState {
    /// The listeners of 'exit' run once in a VM.
    is_exiting: Cell<bool>,
    /// `process.exitCode` is `undefined` until something has set it.
    has_exit_code: Cell<bool>,
    /// The channel to the parent was opened ahead of the program, and what arrives waits for the first listener.
    holds_channel_events: Cell<bool>,
    held_disconnect: Cell<bool>,
    /// The index of the next one in the list of those that wait.
    next_held_message: Cell<u32>,
}

type State<'a> = JsWrapper<'a, ProcessState>;

unsafe extern "C" {
    safe fn Bun__Process__object<'a>(heap: &JsHeap<'a>) -> JsLocal<'a, JSObject>;
    safe fn Bun__Process__objectIfCreated<'a>(heap: &JsHeap<'a>) -> Maybe<'a, JSObject>;
    safe fn Bun__Process__environment(global: &JSGlobalObject) -> JSValue;
    /// A function of `src/js/builtins/ProcessObjectInternals.ts`. Zero with an exception pending if it could not be made.
    safe fn Bun__Process__internalFunction(
        global: &JSGlobalObject,
        which: InternalFunction,
    ) -> JSValue;
    /// `target[name]` or `target[Symbol.for(name)]`, of any value but `null` and `undefined`
    safe fn Bun__Process__readMember(
        global: &JSGlobalObject,
        target: JSValue,
        name: &EncodedSlice<'_>,
        is_registered_symbol: bool,
    ) -> JSValue;
    /// Whether script was asked to stop, or an exception is pending.
    safe fn Bun__Process__mustNotRunScript(global: &JSGlobalObject) -> bool;
    /// What runs until [`leave_realm`] is of the realm and of no `Bun.ModuleGraph`. Returns the context to put back.
    safe fn Bun__ErrorHandlerContext__enterRealm<'a>(
        heap: &JsHeap<'a>,
        previously_entered: &mut u32,
    ) -> JsLocal<'a>;
    safe fn Bun__ErrorHandlerContext__leaveRealm(
        heap: &JsHeap<'_>,
        previous: JsLocal<'_>,
        previously_entered: u32,
    );
    safe fn Bun__Process__exit(global: &JSGlobalObject, code: u8);
    safe fn Bun__logUnhandledException(exception: JSValue);
}

/// The names are those of the exports of `ProcessObjectInternals.ts`.
#[repr(u8)]
#[derive(Clone, Copy)]
enum InternalFunction {
    CreateOnWarning = 0,
    InitializeNextTickQueue = 1,
}

/// The first use of one runs script, so it fails in a thread that is being taken down.
fn internal_function<'a>(
    cx: &mut JsScope<'a>,
    which: InternalFunction,
) -> JsResult<Option<JsLocal<'a, Callable>>> {
    let global = cx.global();
    let function =
        crate::call_zero_is_throw(global, || Bun__Process__internalFunction(global, which))?;
    Ok(JsLocal::new(&cx.heap, function).as_callable())
}

/// `process`, which is made if nothing has read it yet
pub fn process_object<'a>(heap: &JsHeap<'a>) -> JsLocal<'a, JSObject> {
    Bun__Process__object(heap)
}

/// `process.env`
pub fn environment_object<'a>(cx: &mut JsScope<'a>) -> JsResult<JsLocal<'a>> {
    let global = cx.global();
    let environment = crate::call_zero_is_throw(global, || Bun__Process__environment(global))?;
    Ok(JsLocal::new(&cx.heap, environment))
}

/// What `node:diagnostics_channel` hears of `process.execve()` with, while the channel of that name has a subscriber
///
/// The `unsafe` use of the global object only looks up a value, which runs no JavaScript.
pub fn hook_of_execve<'a>(heap: &JsHeap<'a>) -> Option<JsLocal<'a, JSObject>> {
    let global = unsafe { heap.default_realm().global() };
    let hook = diagnostics_channel::hook(global, DiagnosticsHook::ProcessExecve)?;
    JsLocal::new(heap, hook).downcast()
}

fn state<'a>(heap: &JsHeap<'a>) -> State<'a> {
    let realm = heap.default_realm();
    crate::webcore::GlobalScope::process_state(realm, |heap| ProcessState::default().into_js(heap))
}

/// `emitter_prototype`: that of the native `EventEmitter`, with the functions that the program cannot have changed yet
#[unsafe(no_mangle)]
extern "C" fn Bun__Process__didCreate(global: &JSGlobalObject, emitter_prototype: JSValue) {
    JsScope::of(global, |cx| {
        let state = state(&cx.heap);
        let mut read = |name: &[u8]| {
            let value = emitter_prototype.get(cx.global(), name);
            let value = value.expect("a method of EventEmitter");
            let value = JsLocal::new(&cx.heap, value.unwrap_or(JSValue::UNDEFINED));
            value.as_callable().expect("a method of EventEmitter")
        };
        let (emit, listener_count) = (read(b"emit"), read(b"listenerCount"));
        js::set_emit(state, &cx.heap, emit);
        js::set_listener_count(state, &cx.heap, listener_count);
    });
}

#[derive(Clone, Copy)]
enum EmitterMethod {
    Emit,
    ListenerCount,
}

/// All that this file knows of the emitter: `EventEmitter.prototype[method].call(process, event, ...values)`, as the
/// native functions were before the program ran.
fn call_emitter<'a>(
    cx: &mut JsScope<'a>,
    method: EmitterMethod,
    event: JsLocal<'a>,
    values: &[JsLocal<'a>],
) -> JsResult<JSValue> {
    let process = process_object(&cx.heap);
    let state = state(&cx.heap);
    let function = match method {
        EmitterMethod::Emit => js::emit(state, &cx.heap),
        EmitterMethod::ListenerCount => js::listener_count(state, &cx.heap),
    };
    let function = function.expect("process has them from its start");
    let mut operands = [JSValue::UNDEFINED; 4];
    operands[0] = event.to_js();
    for (operand, value) in operands[1..].iter_mut().zip(values) {
        *operand = value.to_js();
    }
    let operands = &operands[..=values.len()];
    let function = function.to_js();
    function.call_for_running_script(cx.global(), process.to_js(), operands)
}

fn name_of_event<'a>(heap: &JsHeap<'a>, event: &'static str) -> JsLocal<'a> {
    heap.create_latin1_string(event.as_bytes()).as_value()
}

/// Whether there was a listener. What one throws is reported, so only a termination is an error.
fn emit<'a>(cx: &mut JsScope<'a>, event: &'static str, values: &[JsLocal<'a>]) -> JsResult<bool> {
    let event = name_of_event(&cx.heap, event);
    Ok(call_emitter(cx, EmitterMethod::Emit, event, values)?.to_boolean())
}

fn listener_count(cx: &mut JsScope<'_>, event: &'static str) -> JsResult<i32> {
    let event = name_of_event(&cx.heap, event);
    Ok(call_emitter(cx, EmitterMethod::ListenerCount, event, &[])?.to_int32())
}

fn has_listener(cx: &mut JsScope<'_>, event: &'static str) -> JsResult<bool> {
    Ok(listener_count(cx, event)? > 0)
}

fn emit_if_heard<'a>(
    cx: &mut JsScope<'a>,
    event: &'static str,
    values: &[JsLocal<'a>],
) -> JsResult<()> {
    if has_listener(cx, event)? {
        emit(cx, event, values)?;
    }
    Ok(())
}

/// A message to the parent's end of the channel, or one of those that `node:cluster` keeps for itself
pub fn emit_message(global: &JSGlobalObject, message: JSValue, handle: JSValue) -> JsResult<()> {
    JsScope::of(global, |cx| {
        let event = if is_internal_message(cx.global(), message)? {
            "internalMessage"
        } else {
            "message"
        };
        let values = [message, handle].map(|value| JsLocal::new(&cx.heap, value));
        emit_if_heard(cx, event, &values)
    })
}

pub fn emit_disconnect(global: &JSGlobalObject) -> JsResult<()> {
    JsScope::of(global, |cx| {
        let state = state(&cx.heap).payload_guard();
        state.held_disconnect.set(state.holds_channel_events.get());
        if state.held_disconnect.get() {
            return Ok(());
        }
        emit_if_heard(cx, "disconnect", &[])
    })
}

/// For native code in C++. It leaves an exception pending.
#[unsafe(no_mangle)]
extern "C" fn Process__emitErrorEvent(global: &JSGlobalObject, error: JSValue) {
    let _ = emit_error(global, error);
}

pub fn emit_error(global: &JSGlobalObject, error: JSValue) -> JsResult<()> {
    JsScope::of(global, |cx| {
        let error = JsLocal::new(&cx.heap, error);
        emit_if_heard(cx, "error", &[error])
    })
}

/// `level` is that of macOS: 2 for "warning" and 4 for "critical".
pub fn emit_memory_pressure(global: &JSGlobalObject, level: i32) -> JsResult<()> {
    JsScope::of(global, |cx| {
        let level = if level == 2 { "warning" } else { "critical" };
        let level = name_of_event(&cx.heap, level);
        emit_if_heard(cx, "memoryPressure", &[level])
    })
}

/// On the next tick, and with whatever `process.emit` is by then
pub(crate) fn emit_worker_event<'a>(cx: &mut JsScope<'a>, worker: JsLocal<'a>) -> JsResult<()> {
    let cx = cx.default_realm();
    let name = "emit";
    let function = create_private_function(
        cx.global(),
        name,
        crate::generated_bindgen::process::Bun__Process__emitThroughScript,
        2,
    );
    let event = name_of_event(&cx.heap, "worker");
    queue_next_tick(cx, &[function, event.to_js(), worker.to_js()])
}

pub(crate) fn emit_through_script<'a>(
    cx: &mut JsScope<'a>,
    event: JsLocal<'a>,
    value: JsLocal<'a>,
) -> bindgen::Result<'a, JsLocal<'a>> {
    let process = process_object(&cx.heap);
    let emit = process.to_js().get(cx.global(), b"emit")?;
    let emit = JsLocal::new(&cx.heap, emit.unwrap_or(JSValue::UNDEFINED));
    let Some(emit) = emit.as_callable() else {
        let global = cx.global();
        let emit = emit.to_js();
        let shown = if emit.is_object() {
            emit.get_class_name(global)?
        } else {
            JSGlobalObject::inspect_for_error_message(global, emit)?
        };
        return Err(cx
            .heap
            .type_error(format_args!("{shown} is not a function")));
    };
    emit.call(cx, process, &[event, value])
}

fn create_private_function(
    global: &JSGlobalObject,
    name: &'static str,
    function: JSHostFn,
    length: u32,
) -> JSValue {
    let options = CreateJSFunctionOptions {
        implementation_visibility: ImplementationVisibility::Private,
        ..Default::default()
    };
    JSFunction::create(global, name, function, length, options)
}

unsafe extern "C" {
    /// All that this file knows of the queue: the object that `initializeNextTickQueue()` fills in and that the engine
    /// drains. `None` in a realm that is not the default one of its thread, whose ticks nobody would run.
    safe fn Bun__Process__nextTickQueue<'a>(heap: &JsHeap<'a>) -> Maybe<'a, JSObject>;
    /// `bun build --compile` has left the function out, so a call of it says so.
    safe fn Bun__Process__isLeftOut(function: JsLocal<'_, Callable>) -> bool;
}

/// `process.nextTick`, at its first read. The empty value with an exception pending if it cannot be made.
#[unsafe(no_mangle)]
extern "C" fn Bun__Process__createNextTick(global: &JSGlobalObject) -> JSValue {
    let function = JsScope::of(global, |cx| {
        let function = create_next_tick(cx);
        function
            .map(JsLocal::to_js)
            .map_err(|error| error.into_js_error(cx.global()))
    });
    crate::to_js_host_fn_result(global, function)
}

/// The function stays known: what a program stores in `process.nextTick` does not change what native code queues with.
fn create_next_tick<'a>(cx: &mut JsScope<'a>) -> bindgen::Result<'a, JsLocal<'a>> {
    let Some(queue) = Bun__Process__nextTickQueue(&cx.heap).get() else {
        let queue_elsewhere =
            crate::generated_bindgen::process::Bun__Process__nextTickInDefaultRealm;
        let options = CreateJSFunctionOptions::default();
        let function = JSFunction::create(cx.global(), "nextTick", queue_elsewhere, 1, options);
        let function = JsLocal::new(&cx.heap, function);
        keep_next_tick(&cx.heap, function);
        return Ok(function);
    };
    let drain = crate::generated_bindgen::process::Bun__Process__drainMicrotasks;
    let drain = create_private_function(cx.global(), "", drain, 1);
    let process = process_object(&cx.heap);
    let Some(initialize) = internal_function(cx, InternalFunction::InitializeNextTickQueue)? else {
        return Ok(JsLocal::UNDEFINED);
    };
    let operands = [
        process.as_value(),
        queue.as_value(),
        JsLocal::new(&cx.heap, drain),
    ];
    let this = cx.heap.default_realm().global_object_value();
    match initialize.call(cx, this, &operands) {
        Ok(function) => {
            keep_next_tick(&cx.heap, function);
            Ok(function)
        }
        Err(error) if Bun__Process__isLeftOut(initialize) => Err(error),
        Err(error) => {
            cx.report(error)?;
            Ok(JsLocal::UNDEFINED)
        }
    }
}

fn keep_next_tick<'a>(heap: &JsHeap<'a>, function: JsLocal<'a>) {
    if let Some(function) = function.downcast::<JSObject>() {
        js::set_next_tick(state(heap), heap, function);
    }
}

/// Without the ticks, which the queue runs itself.
pub(crate) fn drain_microtasks(cx: &mut JsScope<'_>) {
    cx.global().vm().drain_microtasks();
}

/// `process.nextTick(...operands)`: the first is the function to call
fn queue_next_tick(cx: &mut JsScope<'_>, operands: &[JSValue]) -> JsResult<()> {
    const FAILURE: &str = "Failed to call nextTick";
    let known = |heap: &JsHeap<'_>| js::next_tick(state(heap), heap).map(|it| it.to_js());
    let function = match known(&cx.heap) {
        Some(function) => function,
        None => {
            let process = process_object(&cx.heap).to_js();
            let read = process.get(cx.global(), b"nextTick")?;
            let function = known(&cx.heap).or(read.filter(|it| it.is_object()));
            function.ok_or_else(|| cx.global().throw(format_args!("{FAILURE}")))?
        }
    };
    let global = cx.global();
    if !function.is_callable() {
        return Err(global.throw_type_error(format_args!("{FAILURE}")));
    }
    function.call_for_running_script(global, function, operands)?;
    Ok(())
}

/// `function` can carry the async context to run in. That of a `Bun.ModuleGraph` that was stopped is dropped.
pub(crate) fn queue_next_tick_in_context(
    global: &JSGlobalObject,
    function: JSValue,
    value: JSValue,
) -> JsResult<()> {
    unsafe extern "C" {
        safe fn AsyncContextFrame__isOfStoppedGraph(
            global: &JSGlobalObject,
            stored: JSValue,
        ) -> bool;
        /// `undefined` for a function that carries none.
        safe fn AsyncContextFrame__contextOf(stored: JSValue) -> JSValue;
    }
    if AsyncContextFrame__isOfStoppedGraph(global, function) {
        return Ok(());
    }
    let context = AsyncContextFrame__contextOf(function);
    let operands = [function.without_async_context(), value];
    JsScope::of(global, |cx| {
        let context = (!context.is_undefined_or_null()).then(|| JsLocal::new(&cx.heap, context));
        cx.with_async_context(context, |cx| queue_next_tick(cx, &operands))
    })
}

/// For native code in C++. It leaves an exception pending.
#[unsafe(no_mangle)]
extern "C" fn Bun__Process__queueNextTick2(
    global: &JSGlobalObject,
    function: JSValue,
    first: JSValue,
    second: JSValue,
) {
    let _ = queue_next_tick_with_two(global, function, [first, second]);
}

pub fn queue_next_tick_with_two(
    global: &JSGlobalObject,
    function: JSValue,
    values: [JSValue; 2],
) -> JsResult<()> {
    let operands = [function, values[0], values[1]];
    JsScope::of(global, |cx| queue_next_tick(cx, &operands))
}

/// For native code in C++. It leaves an exception pending.
#[unsafe(no_mangle)]
extern "C" fn Bun__Process__queueNextTick(
    global: &JSGlobalObject,
    operands: bun_core::ffi::FfiSlice<'_, JSValue>,
) {
    let _ = JsScope::of(global, |cx| queue_next_tick(cx, operands.as_slice()));
}

pub(crate) fn next_tick_in_default_realm<'a>(
    cx: &mut JsScope<'a>,
    callback_and_arguments: &'a [JsLocal<'a>],
) -> JsResult<()> {
    let callback = callback_and_arguments.first().copied();
    let callback = callback.unwrap_or(JsLocal::UNDEFINED);
    if callback.as_callable().is_none() {
        return Err(cx.throw_invalid_arg_type(c"callback", c"function", callback));
    }
    let global = cx.global().bun_vm().global();
    let operands = JsLocal::to_js_slice(callback_and_arguments);
    JsScope::of(global, |cx| queue_next_tick(cx, operands))
}

fn is_text(value: JSValue, global: &JSGlobalObject, text: &'static str) -> JsResult<bool> {
    if !value.is_string_literal() {
        return Ok(false);
    }
    Ok(value.to_js_string_view(global)?.eq_ascii(text.as_bytes()))
}

const DEPRECATION_WARNING: &str = "DeprecationWarning";

/// `process.emitWarning(error)`, for an error that is complete
fn emit_warning_error<'a>(cx: &mut JsScope<'a>, error: JSValue) -> JsResult<()> {
    let cx = cx.default_realm();
    let name = error.get(cx.global(), b"name")?;
    let name = name.unwrap_or(JSValue::UNDEFINED);
    let mut function: JSHostFn = crate::generated_bindgen::process::Bun__Process__emitWarningEvent;
    if is_text(name, cx.global(), DEPRECATION_WARNING)? {
        let process = process_object(&cx.heap).to_js();
        let global = cx.global();
        let is_set = |name: &[u8]| -> JsResult<bool> {
            Ok(process.get(global, name)?.is_some_and(JSValue::to_boolean))
        };
        if is_set(b"noDeprecation")? {
            return Ok(());
        }
        if is_set(b"throwDeprecation")? {
            function = crate::generated_bindgen::process::Bun__Process__throwWarning;
        }
    }
    let function = create_private_function(cx.global(), "", function, 1);
    queue_next_tick(cx, &[function, error])
}

/// `process.emitWarning()`, also for native code, which passes `undefined` for what it leaves out
pub fn emit_warning<'a>(
    cx: &mut JsScope<'a>,
    warning: JsLocal<'a>,
    kind: JsLocal<'a>,
    code: JsLocal<'a>,
    _constructor: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    let cx = cx.default_realm();
    let global = cx.global();
    let (warning, mut kind, mut code) = (warning.to_js(), kind.to_js(), code.to_js());
    let mut detail = JSValue::UNDEFINED;
    if is_text(kind, global, DEPRECATION_WARNING)? {
        let process = process_object(&cx.heap).to_js();
        let global = cx.global();
        let is_silenced = process.get(global, b"noDeprecation")?;
        if is_silenced.is_some_and(JSValue::to_boolean) {
            return Ok(());
        }
    }
    let global = cx.global();
    if kind.is_object() && !kind.is_array() {
        kind = read_warning_options(global, kind, &mut code, &mut detail)?;
    }
    if kind.is_undefined() {
        kind = EncodedSlice::latin1(b"Warning").to_js(global);
    } else if !kind.is_string_literal() {
        let kind = JsLocal::new(&cx.heap, kind);
        return Err(cx.throw_invalid_arg_type(c"type", c"string", kind).into());
    }
    if code.is_callable() {
        code = JSValue::UNDEFINED;
    } else if !code.is_undefined() && !code.is_string_literal() {
        let code = JsLocal::new(&cx.heap, code);
        return Err(cx.throw_invalid_arg_type(c"code", c"string", code).into());
    }
    let global = cx.global();
    let error = if warning.is_string_literal() {
        let mut message = warning.to_bun_string(global)?;
        if message.length() == 0 {
            message = BunString::static_("Warning");
        }
        let error = message.to_error_instance(global);
        error.put_non_enumerable(global, b"name", kind);
        error
    } else if warning.is_error() {
        warning
    } else {
        let warning = JsLocal::new(&cx.heap, warning);
        let expected = c"string or Error";
        return Err(cx
            .throw_invalid_arg_type(c"warning", expected, warning)
            .into());
    };
    if !code.is_undefined() {
        error.put_non_enumerable(global, b"code", code);
    }
    if !detail.is_undefined() {
        error.put_non_enumerable(global, b"detail", detail);
    }
    Ok(emit_warning_error(cx, error)?)
}

/// `{ ctor, code, detail, type }`. Returns the type.
fn read_warning_options(
    global: &JSGlobalObject,
    options: JSValue,
    code: &mut JSValue,
    detail: &mut JSValue,
) -> JsResult<JSValue> {
    let read = |name: &[u8]| -> JsResult<JSValue> {
        Ok(options.get(global, name)?.unwrap_or(JSValue::UNDEFINED))
    };
    read(b"ctor")?;
    *code = read(b"code")?;
    *detail = read(b"detail")?;
    if !detail.is_string_literal() {
        *detail = JSValue::UNDEFINED;
    }
    let kind = read(b"type")?;
    Ok(if kind.to_boolean() {
        kind
    } else {
        JSValue::UNDEFINED
    })
}

/// For native code in C++. It leaves an exception pending.
#[unsafe(no_mangle)]
extern "C" fn Bun__Process__emitWarning(
    global: &JSGlobalObject,
    warning: JSValue,
    kind: JSValue,
    code: JSValue,
    constructor: JSValue,
) {
    let _ = emit_warning_of_values(global, [warning, kind, code, constructor]);
}

pub(crate) fn emit_warning_of_values(
    global: &JSGlobalObject,
    operands: [JSValue; 4],
) -> JsResult<()> {
    JsScope::of(global, |cx| {
        let [warning, kind, code, constructor] = operands.map(|it| JsLocal::new(&cx.heap, it));
        emit_warning(cx, warning, kind, code, constructor)
            .map_err(|error| error.into_js_error(cx.global()))
    })
}

pub(crate) fn emit_warning_event<'a>(cx: &mut JsScope<'a>, warning: JsLocal<'a>) -> JsResult<()> {
    emit(cx.default_realm(), "warning", &[warning])?;
    Ok(())
}

pub(crate) fn throw_warning<'a>(
    _cx: &mut JsScope<'a>,
    warning: JsLocal<'a>,
) -> bindgen::Result<'a, JsLocal<'a>> {
    Err(bindgen::Error::from_value(warning))
}

/// `None` if warnings are not printed. Node.js too adds its printer as an ordinary listener while it starts, so
/// `removeAllListeners("warning")` takes it away.
#[unsafe(no_mangle)]
extern "C" fn Bun__Process__createDefaultWarningListener(global: &JSGlobalObject) -> JSValue {
    unsafe extern "C" {
        safe fn Bun__NODE_NO_WARNINGS() -> bool;
        safe static Bun__Node__ProcessNoWarnings: core::sync::atomic::AtomicBool;
    }
    if Bun__NODE_NO_WARNINGS()
        || Bun__Node__ProcessNoWarnings.load(core::sync::atomic::Ordering::Relaxed)
    {
        return JSValue::ZERO;
    }
    let print = crate::generated_bindgen::process::Bun__Process__defaultOnWarning;
    JSFunction::create(global, "onWarning", print, 1, Default::default())
}

/// The path of `--redirect-warnings`, or that of `NODE_REDIRECT_WARNINGS`
fn path_of_redirected_warnings(global: &JSGlobalObject) -> JsResult<JSValue> {
    unsafe extern "C" {
        safe fn Bun__Node__getRedirectWarnings() -> BunString;
        safe fn Bun__getEnvValue<'a>(
            global: &'a JSGlobalObject,
            name: &EncodedSlice<'_>,
            value: &mut EncodedSlice<'a>,
        ) -> bool;
    }
    let from_flag = Bun__Node__getRedirectWarnings();
    if !from_flag.is_dead() {
        return from_flag.into_js(global);
    }
    let mut value = EncodedSlice::EMPTY;
    let name = EncodedSlice::latin1(b"NODE_REDIRECT_WARNINGS");
    if Bun__getEnvValue(global, &name, &mut value) && !value.is_empty() {
        return Ok(value.to_js(global));
    }
    Ok(JSValue::UNDEFINED)
}

/// What prints a warning, which JavaScript makes for the first one. `None` in a thread that is being taken down: a call into
/// JavaScript is dropped there and gives `undefined`.
fn printer_of_warnings<'a>(
    cx: &mut JsScope<'a>,
) -> bindgen::Result<'a, Option<JsLocal<'a, Callable>>> {
    unsafe extern "C" {
        safe fn Bun__Node__getDisabledWarnings(global: &JSGlobalObject) -> JSValue;
        fn Bun__Process__writeWarning(
            global: *mut JSGlobalObject,
            frame: *mut crate::CallFrame,
        ) -> JSValue;
        safe fn lk_process_writes_warnings_itself() -> bool;
    }
    if let Some(printer) = js::on_warning(state(&cx.heap), &cx.heap) {
        return Ok(Some(printer));
    }
    let process = process_object(&cx.heap);
    let global = cx.global();
    let mut path = path_of_redirected_warnings(global)?;
    if path.is_undefined() && lk_process_writes_warnings_itself() {
        path = JSValue::TRUE;
    }
    let disabled = crate::call_zero_is_throw(global, || Bun__Node__getDisabledWarnings(global))?;
    let write = create_private_function(global, "", Bun__Process__writeWarning, 2);
    let Some(create) = internal_function(cx, InternalFunction::CreateOnWarning)? else {
        return Ok(None);
    };
    let operands = [process.to_js(), path, disabled, write].map(|it| JsLocal::new(&cx.heap, it));
    let printer = create.call(cx, JsLocal::UNDEFINED, &operands)?;
    let Some(printer) = printer.as_callable() else {
        return Ok(None);
    };
    js::set_on_warning(state(&cx.heap), &cx.heap, printer);
    Ok(Some(printer))
}

pub(crate) fn default_on_warning<'a>(
    cx: &mut JsScope<'a>,
    this: JsLocal<'a>,
    warning: JsLocal<'a>,
) -> bindgen::Result<'a, JsLocal<'a>> {
    match this.downcast::<JSObject>() {
        Some(process) => match cx.in_realm_of(process) {
            Some(realm) => print_warning(realm, warning),
            None => print_warning(cx, warning),
        },
        None => print_warning(cx, warning),
    }
}

fn print_warning<'a>(
    cx: &mut JsScope<'a>,
    warning: JsLocal<'a>,
) -> bindgen::Result<'a, JsLocal<'a>> {
    let cx = cx.default_realm();
    let process = process_object(&cx.heap);
    match printer_of_warnings(cx)? {
        Some(printer) => printer.call(cx, process, &[warning]),
        None => Ok(JsLocal::UNDEFINED),
    }
}

/// Node.js calls an object with a `stack` of its own an error.
pub(crate) fn is_like_error(global: &JSGlobalObject, value: JSValue) -> JsResult<bool> {
    if !value.is_object() {
        return Ok(false);
    }
    value.has_own_property_value(global, EncodedSlice::latin1(b"stack").to_js(global))
}

/// Text for any value, without running anything of the program
pub(crate) fn describe_without_side_effects(
    global: &JSGlobalObject,
    value: JSValue,
) -> JsResult<JSValue> {
    if value.is_object() {
        return Ok(EncodedSlice::latin1(b"[object Object]").to_js(global));
    }
    if value.is_symbol() {
        let description = value.get_description(global);
        let parts = [
            EncodedSlice::latin1(b"Symbol("),
            description.to_encoded_slice(),
            EncodedSlice::latin1(b")"),
        ];
        let text = bun_core::WTFString::try_concat(parts)?;
        return BunString::from_wtf(text).into_js(global);
    }
    if value.is_string_literal() {
        return Ok(value);
    }
    value.to_bun_string(global)?.into_js(global)
}

/// Two warnings for a rejection that nobody handles. What goes wrong on the way is dropped, unless script has to stop.
pub(crate) fn warn_of_unhandled_rejection(global: &JSGlobalObject, reason: JSValue) {
    const NAME: &[u8] = b"UnhandledPromiseRejectionWarning";
    if global.has_pending_termination_exception() {
        return;
    }
    let warning = global.create_error_instance(format_args!(
        "Unhandled promise rejection. This error originated either by throwing inside of an async function without a \
         catch block, or by rejecting a promise which was not handled with .catch(). To terminate the bun process on \
         unhandled promise rejection, use the CLI flag `--unhandled-rejections=strict`."
    ));
    let name = EncodedSlice::latin1(NAME).to_js(global);
    warning.put_non_enumerable(global, b"name", name);

    let Ok(is_like_error) = unless_stopped(global, is_like_error(global, reason)) else {
        return;
    };
    let mut shown = None;
    if is_like_error == Some(true) {
        let Ok(stack) = unless_stopped(global, reason.get(global, b"stack")) else {
            return;
        };
        if let Some(stack) = stack {
            let stack = stack.unwrap_or(JSValue::UNDEFINED);
            warning.put(global, b"stack", stack);
            shown = Some(stack);
        }
    }
    if shown.is_none() {
        let described = describe_without_side_effects(global, reason);
        let Ok(described) = unless_stopped(global, described) else {
            return;
        };
        shown = described;
    }
    let shown = shown.unwrap_or(JSValue::UNDEFINED);
    let undefined = JSValue::UNDEFINED;
    let emitted = emit_warning_of_values(global, [shown, name, undefined, undefined]);
    if unless_stopped(global, emitted).is_ok() {
        let emitted = JsScope::of(global, |cx| emit_warning_error(cx, warning));
        let _ = unless_stopped(global, emitted);
    }
}

/// `None` for what has thrown, which is dropped. `Err` if script has to stop, and then the exception stays.
fn unless_stopped<T>(
    global: &JSGlobalObject,
    result: JsResult<T>,
) -> Result<Option<T>, crate::Stopped> {
    match result {
        Ok(value) => Ok(Some(value)),
        Err(JsError::Terminated) => Err(crate::Stopped),
        Err(_) if global.clear_exception_except_termination() => Ok(None),
        Err(_) => Err(crate::Stopped),
    }
}

/// The handlers of `process` are those of the realm: they run as it, whichever `Bun.ModuleGraph` an error is of.
fn in_context_of_realm<'a, R>(cx: &mut JsScope<'a>, run: impl FnOnce(&mut JsScope<'a>) -> R) -> R {
    let mut previously_entered = 0;
    let previous = Bun__ErrorHandlerContext__enterRealm(&cx.heap, &mut previously_entered);
    let result = run(cx);
    Bun__ErrorHandlerContext__leaveRealm(&cx.heap, previous, previously_entered);
    result
}

/// Whether a handler took the exception. It can come from a `node:vm` context, which has no `process` of its own.
pub(crate) fn handle_uncaught_exception(
    global: &JSGlobalObject,
    exception: JSValue,
    is_rejection: bool,
) -> bool {
    JsScope::of(global, |cx| {
        let cx = cx.default_realm();
        if cx.heap.has_pending_termination() {
            return true;
        }
        in_context_of_realm(cx, |cx| {
            handle_uncaught_exception_in_realm(cx, exception, is_rejection).unwrap_or(true)
        })
    })
}

/// `Err` once script has to stop.
fn handle_uncaught_exception_in_realm(
    cx: &mut JsScope<'_>,
    exception: JSValue,
    is_rejection: bool,
) -> JsResult<bool> {
    /// Node.js's `InvalidFatalExceptionMonkeyPatching`
    const FATAL_EXCEPTION_IS_NO_FUNCTION: u8 = 6;

    let process = process_object(&cx.heap).to_js();
    let global = cx.global();
    let fatal_exception = unless_stopped(global, process.get(global, b"_fatalException"));
    let Ok(fatal_exception) = fatal_exception else {
        return Ok(true);
    };
    if fatal_exception.is_some_and(|it| !it.is_some_and(JSValue::is_callable)) {
        Bun__Process__exit(global, FATAL_EXCEPTION_IS_NO_FUNCTION);
        return Ok(true);
    }

    let origin = if is_rejection {
        "unhandledRejection"
    } else {
        "uncaughtException"
    };
    let values = [
        JsLocal::new(&cx.heap, exception),
        name_of_event(&cx.heap, origin),
    ];
    emit_if_heard(cx, "uncaughtExceptionMonitor", &values)?;

    let state = state(&cx.heap);
    let capture = js::uncaught_exception_capture_callback(state, &cx.heap);
    if let Some(capture) = capture.and_then(JsLocal::as_callable) {
        let result = capture.call(cx, capture, &values);
        if let Err(error) = result {
            let error = error.into_js_error(cx.global());
            let global = cx.global();
            if matches!(error, JsError::Terminated) || global.has_pending_termination_exception() {
                return Ok(true);
            }
            Bun__logUnhandledException(global.take_exception(error));
            Bun__Process__exit(global, 1);
        }
        return Ok(true);
    }
    if !has_listener(cx, "uncaughtException")? {
        return Ok(false);
    }
    emit(cx, "uncaughtException", &values)?;
    Ok(true)
}

/// `global` has the `process` whose listeners hear of it. A context of `node:vm` has none.
fn is_realm_with_process(global: &JSGlobalObject) -> bool {
    let heap = JsHeap::from_global(global);
    heap.realm_of_global_object(heap.global_object_value().as_value())
        .is_some()
}

/// Whether there was a listener.
pub(crate) fn handle_unhandled_rejection(
    global: &JSGlobalObject,
    reason: JSValue,
    promise: JSValue,
) -> bool {
    if !is_realm_with_process(global) {
        return false;
    }
    if global.has_pending_termination_exception() {
        return true;
    }
    JsScope::of(global, |cx| {
        in_context_of_realm(cx, |cx| {
            let values = [reason, promise].map(|it| JsLocal::new(&cx.heap, it));
            let Ok(is_heard) = has_listener(cx, "unhandledRejection") else {
                return true;
            };
            if is_heard {
                let _ = emit(cx, "unhandledRejection", &values);
            }
            is_heard
        })
    })
}

/// Someone has handled a rejection that was reported. Whether there was a listener.
pub(crate) fn emit_handled_promise(global: &JSGlobalObject, promise: JSValue) -> bool {
    if !is_realm_with_process(global) {
        return false;
    }
    if global.has_pending_termination_exception() {
        return true;
    }
    if crate::VirtualMachineRef::allow_rejection_handled_warning(global.bun_vm()) {
        let text = |text: &'static [u8]| EncodedSlice::latin1(text).to_js(global);
        let operands = [
            text(b"Promise rejection was handled asynchronously"),
            text(b"PromiseRejectionHandledWarning"),
            JSValue::UNDEFINED,
            JSValue::UNDEFINED,
        ];
        if unless_stopped(global, emit_warning_of_values(global, operands)).is_err() {
            return true;
        }
    }
    JsScope::of(global, |cx| {
        let promise = JsLocal::new(&cx.heap, promise);
        let Ok(is_heard) = has_listener(cx, "rejectionHandled") else {
            return true;
        };
        if is_heard {
            let _ = emit(cx, "rejectionHandled", &[promise]);
        }
        is_heard
    })
}

pub(crate) fn set_uncaught_exception_capture_callback<'a>(
    cx: &mut JsScope<'a>,
    callback: JsLocal<'a>,
) -> bindgen::Result<'a, ()> {
    let current = js::uncaught_exception_capture_callback(state(&cx.heap), &cx.heap);
    if callback.to_js().is_null() {
        js::clear_uncaught_exception_capture_callback(state(&cx.heap));
        return Ok(());
    }
    if callback.as_callable().is_none() {
        return Err(cx
            .throw_invalid_arg_type(c"fn", c"function or null", callback)
            .into());
    }
    if current.is_some() {
        return Err(cx.heap.error_with_code(
            ErrorCode::UNCAUGHT_EXCEPTION_CAPTURE_ALREADY_SET,
            format_args!(
                "`process.setupUncaughtExceptionCapture()` was called while a capture callback was already active"
            ),
        ));
    }
    js::set_uncaught_exception_capture_callback(state(&cx.heap), &cx.heap, callback);
    Ok(())
}

pub(crate) fn has_uncaught_exception_capture_callback(heap: &JsHeap<'_>) -> bool {
    js::uncaught_exception_capture_callback(state(heap), heap).is_some()
}

/// For `process.report.reportOnUncaughtException`.
#[unsafe(no_mangle)]
extern "C" fn Bun__Process__hasCaptureCallback(global: &JSGlobalObject) -> bool {
    has_uncaught_exception_capture_callback(JsHeap::from_global(global))
}

pub(crate) fn fatal_exception<'a>(
    cx: &mut JsScope<'a>,
    error: JsLocal<'a>,
    from_promise: bool,
) -> bool {
    handle_uncaught_exception(cx.global(), error.to_js(), from_promise)
}

/// `code` as `process.exitCode` takes it. `null` and `undefined` change nothing.
fn set_exit_code<'a>(cx: &mut JsScope<'a>, code: JsLocal<'a>) -> bindgen::Result<'a, ()> {
    if code.is_undefined_or_null() {
        return Ok(());
    }
    let global = cx.global();
    let mut code = code.to_js();
    if code.is_string_literal() && code.to_boolean() {
        let number = code.to_number(global)?;
        if !number.is_nan() {
            code = JSValue::js_number(number);
        }
    }
    let Some(number) = code.get_number() else {
        let code = JsLocal::new(&cx.heap, code);
        return Err(cx.throw_invalid_arg_type(c"code", c"number", code).into());
    };
    let limit = crate::MAX_SAFE_INTEGER as f64;
    let expected = if !code.is_integer() {
        "an integer"
    } else if !(-limit..=limit).contains(&number) {
        ">= -9007199254740991 && <= 9007199254740991"
    } else {
        let status = (number as i64 % 256) as u8;
        global.bun_vm().exit_handler.exit_code.set(status);
        state(&cx.heap).payload_guard().has_exit_code.set(true);
        return Ok(());
    };
    let options = crate::RangeErrorOptions {
        field_name: b"code",
        msg: expected.as_bytes(),
        ..Default::default()
    };
    let number = bun_core::fmt::NodeNumber(number);
    Err(global.throw_range_error(number, options).into())
}

/// The setter of `process.exitCode`. False with an exception pending.
#[unsafe(no_mangle)]
extern "C" fn Bun__Process__setExitCode(global: &JSGlobalObject, code: JSValue) -> bool {
    JsScope::of(global, |cx| {
        let code = JsLocal::new(&cx.heap, code);
        set_exit_code(cx, code)
            .map_err(|error| error.into_js_error(cx.global()))
            .is_ok()
    })
}

/// The getter of `process.exitCode`.
#[unsafe(no_mangle)]
extern "C" fn Bun__Process__getExitCode(global: &JSGlobalObject) -> JSValue {
    let state = state(JsHeap::from_global(global)).payload_guard();
    if !state.has_exit_code.get() {
        return JSValue::UNDEFINED;
    }
    JSValue::js_number_from_int32(global.bun_vm().exit_handler.exit_code.get().into())
}

/// It makes `process`, because the end of a program that has none runs nothing.
pub(crate) fn run_when_process_exits<'a>(heap: &JsHeap<'a>, function: JsLocal<'a>) {
    process_object(heap);
    let state = state(heap);
    match function.as_callable() {
        Some(function) => js::set_runs_when_process_exits(state, heap, function),
        None => js::clear_runs_when_process_exits(state),
    }
}

/// What the function above has thrown is handed back, taken. `Err` if script has to stop.
fn call_what_runs_when_process_exits(
    cx: &mut JsScope<'_>,
) -> Result<Option<JSValue>, crate::Stopped> {
    let Some(function) = js::runs_when_process_exits(state(&cx.heap), &cx.heap) else {
        return Ok(None);
    };
    let Err(error) = function.call(cx, function, &[]) else {
        return Ok(None);
    };
    let error = error.into_js_error(cx.global());
    let global = cx.global();
    if matches!(error, JsError::Terminated) || global.has_pending_termination_exception() {
        return Err(crate::Stopped);
    }
    Ok(Some(global.take_exception(error)))
}

fn report_at_event_loop(global: &JSGlobalObject, exception: JSValue) {
    crate::virtual_machine_exports::report_unhandled_error(global, exception);
}

/// The listeners of 'exit', once
fn dispatch_exit(cx: &mut JsScope<'_>, code: u8) -> JsResult<()> {
    let is_exiting = state(&cx.heap).payload_guard().is_exiting.replace(true);
    if is_exiting || Bun__Process__mustNotRunScript(cx.global()) {
        return Ok(());
    }
    let Ok(thrown) = call_what_runs_when_process_exits(cx) else {
        return Ok(());
    };
    let process = process_object(&cx.heap).to_js();
    process.put(cx.global(), b"_exiting", JSValue::TRUE);
    let code = JsLocal::new(&cx.heap, JSValue::js_number_from_int32(code.into()));
    emit_if_heard(cx, "exit", &[code])?;
    if let Some(thrown) = thrown
        && !Bun__Process__mustNotRunScript(cx.global())
    {
        report_at_event_loop(cx.global(), thrown);
    }
    Ok(())
}

/// Nothing if the program has never come to `process`.
pub(crate) fn dispatch_on_exit(global: &JSGlobalObject, code: u8) {
    JsScope::of(global, |cx| {
        if Bun__Process__objectIfCreated(&cx.heap).get().is_none() {
            return;
        }
        if code > 0 {
            state(&cx.heap).payload_guard().has_exit_code.set(true);
        }
        let _ = dispatch_exit(cx, code);
    });
}

/// As above, for 'beforeExit'. What its listeners have queued runs before this returns.
pub(crate) fn dispatch_on_before_exit(global: &JSGlobalObject, code: u8) -> JsResult<()> {
    JsScope::of(global, |cx| {
        if Bun__Process__objectIfCreated(&cx.heap).get().is_none() {
            return Ok(());
        }
        let vm = cx.global().bun_vm();
        crate::virtual_machine_exports::exit_during_uncaught_exception(vm);
        let code = JsLocal::new(&cx.heap, JSValue::js_number_from_int32(code.into()));
        if emit(cx, "beforeExit", &[code])? {
            let _ = cx.drain_microtasks();
        }
        Ok(())
    })
}

/// Does not return to a script in a worker that ends. If the parent asks for the end right before `reallyExit` is called, that
/// call is dropped as every other in a thread that is stopping, and the engine would look for the request some thousand
/// steps later.
pub(crate) fn exit<'a>(cx: &mut JsScope<'a>, code: JsLocal<'a>) -> bindgen::Result<'a, ()> {
    set_exit_code(cx, code)?;
    let cx = cx.default_realm();
    let exit_code = |cx: &mut JsScope<'_>| cx.global().bun_vm().exit_handler.exit_code.get();
    let code = exit_code(cx);
    dispatch_on_exit(cx.global(), code);
    cx.heap.check_termination()?;
    let process = process_object(&cx.heap);
    let global = cx.global();
    let really_exit = process.to_js().get(global, b"reallyExit")?;
    let really_exit = really_exit.unwrap_or(JSValue::UNDEFINED);
    if !really_exit.is_callable() {
        let message = format_args!("process.reallyExit is not a function");
        return Err(global.throw_type_error(message).into());
    }
    let code = JSValue::js_number_from_int32(exit_code(cx).into());
    really_exit.call_for_running_script(cx.global(), process.to_js(), &[code])?;
    let vm = cx.global().bun_vm();
    if vm.worker_ref().is_some() && !vm.script_allowed() {
        cx.global().vm().notify_need_termination();
        cx.heap.check_termination()?;
    }
    Ok(())
}

/// The listeners of 'exit' do not run, and the native end of the process does. Returns only in a worker.
pub(crate) fn really_exit<'a>(cx: &mut JsScope<'a>, code: JsLocal<'a>) {
    let cx = cx.default_realm();
    let mut code = match code.to_js() {
        code if code.is_any_int() => code.get_number().unwrap_or_default() as i64 as u8,
        _ => 0,
    };
    let was_exiting = state(&cx.heap).payload_guard().is_exiting.replace(true);
    if !was_exiting && let Ok(Some(thrown)) = call_what_runs_when_process_exits(cx) {
        let global = cx.global();
        let exit_code = &global.bun_vm().exit_handler.exit_code;
        exit_code.set(code);
        report_at_event_loop(global, thrown);
        code = exit_code.get();
    }
    Bun__Process__exit(cx.global(), code);
}

/// `target[Symbol.for(symbol)] || target[name]`, called if it can be
fn call_member<'a>(
    cx: &mut JsScope<'a>,
    target: JsLocal<'a>,
    symbol: &'static [u8],
    name: &'static [u8],
) -> JsResult<()> {
    if target.is_undefined_or_null() {
        return Ok(());
    }
    let target = target.to_js();
    let global = cx.global();
    let read = |name: &'static [u8], is_registered_symbol| {
        let name = EncodedSlice::latin1(name);
        crate::call_zero_is_throw(global, || {
            Bun__Process__readMember(global, target, &name, is_registered_symbol)
        })
    };
    let mut member = read(symbol, true)?;
    if !member.to_boolean() {
        member = read(name, false)?;
    }
    if member.is_callable() {
        member.call_for_running_script(global, target, &[])?;
    }
    Ok(())
}

pub(crate) fn r#ref<'a>(cx: &mut JsScope<'a>, target: JsLocal<'a>) -> JsResult<()> {
    call_member(cx, target, b"nodejs.ref", b"ref")
}

pub(crate) fn unref<'a>(cx: &mut JsScope<'a>, target: JsLocal<'a>) -> JsResult<()> {
    call_member(cx, target, b"nodejs.unref", b"unref")
}

/// `target[name]` of an object, or `None` where it has no such property: one that is there and `undefined` is `Some`.
pub fn member_if_present(
    global: &JSGlobalObject,
    target: JSValue,
    name: &'static [u8],
) -> JsResult<Option<JSValue>> {
    let name = EncodedSlice::latin1(name);
    if !target.has_property_value(global, name.to_js(global))? {
        return Ok(None);
    }
    crate::call_zero_is_throw(global, || {
        Bun__Process__readMember(global, target, &name, false)
    })
    .map(Some)
}

/// `process.stdin`, which it resumes
pub(crate) fn open_stdin<'a>(cx: &mut JsScope<'a>) -> JsResult<JsLocal<'a>> {
    let cx = cx.default_realm();
    let process = process_object(&cx.heap).to_js();
    let global = cx.global();
    let Some(stdin) = member_if_present(global, process, b"stdin")? else {
        return Ok(JsLocal::UNDEFINED);
    };
    if !stdin.is_object() {
        return Err(global.throw_type_error(format_args!("stdin is not an object")));
    }
    if let Some(resume) = stdin.get(global, b"resume")?.filter(|it| !it.is_null()) {
        if !resume.is_callable() {
            return Err(global.throw_type_error(format_args!("stdin.resume is not a function")));
        }
        resume.call_for_running_script(global, stdin, &[])?;
    }
    Ok(JsLocal::new(&cx.heap, stdin))
}

/// `process.cwd()` as of its last call, unless `process.chdir()` has run since
pub fn cached_cwd<'a>(heap: &JsHeap<'a>) -> Option<JsLocal<'a, JSString>> {
    js::cached_cwd(state(heap), heap)
}

pub fn set_cached_cwd<'a>(heap: &JsHeap<'a>, directory: JsLocal<'a, JSString>) {
    js::set_cached_cwd(state(heap), heap, directory);
}

pub fn clear_cached_cwd(heap: &JsHeap<'_>) {
    js::clear_cached_cwd(state(heap));
}

/// Whether a listener ran. Node.js has a watcher for each name, so every name of the number has its event.
pub(crate) fn on_signal(global: &JSGlobalObject, number: i32) -> bool {
    JsScope::of(global, |cx| {
        let is_heard = |name: &&'static str| has_listener(cx, name).unwrap_or(false);
        let names: Vec<_> = process_signals::names_of(number).filter(is_heard).collect();
        if names.is_empty() {
            return false;
        }
        let context = match context_of_signal(cx, number) {
            Ok(context) => context,
            Err(error) => {
                let _ = report_error_or_terminate(cx.global(), error);
                return false;
            }
        };
        cx.with_async_context(context, |cx| {
            let mut has_fired = false;
            for name in names {
                let values = [
                    name_of_event(&cx.heap, name),
                    JsLocal::new(&cx.heap, JSValue::js_number_from_int32(number)),
                ];
                has_fired |= emit(cx, name, &values).unwrap_or(false);
            }
            has_fired
        })
    })
}

/// The async context that the first listener of the signal was added in
fn context_of_signal<'a>(cx: &mut JsScope<'a>, number: i32) -> JsResult<Option<JsLocal<'a>>> {
    let Some(contexts) = js::contexts_of_signals(state(&cx.heap), &cx.heap) else {
        return Ok(None);
    };
    let context = contexts.to_js().get_index(cx.global(), number as u32)?;
    Ok((!context.is_undefined_or_null()).then(|| JsLocal::new(&cx.heap, context)))
}

fn set_context_of_signal(cx: &mut JsScope<'_>, number: i32, context: JSValue) -> JsResult<()> {
    let state = state(&cx.heap);
    let contexts = match js::contexts_of_signals(state, &cx.heap) {
        Some(contexts) => contexts,
        None if context.is_undefined() => return Ok(()),
        None => {
            let contexts = JSValue::create_empty_object_with_null_prototype(cx.global());
            let contexts = JsLocal::new(&cx.heap, contexts);
            let contexts = contexts.downcast::<JSObject>();
            let contexts = contexts.expect("it was made as one");
            js::set_contexts_of_signals(state, &cx.heap, contexts);
            contexts
        }
    };
    contexts
        .to_js()
        .put_index(cx.global(), number as u32, context)
}

/// The engine handles some signals itself, and nothing may take them away from it.
fn is_signal_of_engine(global: &JSGlobalObject, number: i32) -> bool {
    unsafe extern "C" {
        safe fn Bun__Process__isSignalOfEngine(global: &JSGlobalObject, number: c_int) -> bool;
    }
    Bun__Process__isSignalOfEngine(global, number)
}

/// The handler of the system is one for each number, so the listeners of all its names count.
fn signal_listeners_changed(cx: &mut JsScope<'_>, number: i32, is_added: bool) -> JsResult<()> {
    let mut count = 0;
    let mut has_name = false;
    for name in process_signals::names_of(number) {
        count += listener_count(cx, name)?;
        has_name = true;
    }
    if !has_name {
        count = listener_count(cx, "SIGINFO")?;
    }
    crate::posix_signal_handle::listener_count_changed(number, count);
    if !process_signals::can_be_handled(number) || is_signal_of_engine(cx.global(), number) {
        return Ok(());
    }
    if is_added {
        if process_signals::set_has_listener(number, true) {
            let context = cx.heap.async_local_stores();
            let context = context.map_or(JSValue::UNDEFINED, JsLocal::to_js);
            set_context_of_signal(cx, number, context)?;
            crate::posix_signal_handle::ensure_signal_handler();
            handle_signal(number, true);
        }
    } else if count == 0 && process_signals::set_has_listener(number, false) {
        set_context_of_signal(cx, number, JSValue::UNDEFINED)?;
        handle_signal(number, false);
    }
    Ok(())
}

#[cfg(unix)]
fn handle_signal(number: i32, is_heard: bool) {
    if is_heard {
        process_signals::posix::install_forwarder(number);
    } else {
        process_signals::posix::uninstall_forwarder(number);
    }
}

#[cfg(windows)]
fn handle_signal(number: i32, is_heard: bool) {
    unsafe extern "C" {
        safe fn Bun__watchConsoleSignal(number: c_int, is_watched: bool);
    }
    Bun__watchConsoleSignal(number, is_heard);
}

/// The native emitter of `process` calls this after a listener was added or removed. Only the main thread hears signals
/// and has a channel.
#[unsafe(no_mangle)]
extern "C" fn Bun__Process__didChangeListeners(
    global: &JSGlobalObject,
    event: &BunString,
    is_added: bool,
) {
    if !global.bun_vm().is_main_thread.get() {
        return;
    }
    let _ = JsScope::of(global, |cx| {
        if event.eq_ascii(b"memoryPressure") {
            memory_pressure_listeners_changed(cx, is_added)
        } else if event.eq_ascii(b"message") || event.eq_ascii(b"disconnect") {
            channel_listeners_changed(cx, is_added)
        } else if let Some(number) = process_signals::number_of(&event.to_utf8()) {
            signal_listeners_changed(cx, number, is_added)
        } else {
            Ok(())
        }
    });
}

fn memory_pressure_listeners_changed(cx: &mut JsScope<'_>, is_added: bool) -> JsResult<()> {
    unsafe extern "C" {
        safe fn Bun__MemoryPressure__install(global: &JSGlobalObject);
        safe fn Bun__MemoryPressure__uninstall(global: &JSGlobalObject);
    }
    let count = listener_count(cx, "memoryPressure")?;
    if is_added && count == 1 {
        Bun__MemoryPressure__install(cx.global());
    } else if !is_added && count == 0 {
        Bun__MemoryPressure__uninstall(cx.global());
    }
    Ok(())
}

unsafe extern "C" {
    safe fn Bun__GlobalObject__hasIPC(global: &JSGlobalObject) -> bool;
    safe fn Bun__ensureProcessIPCInitialized(global: &JSGlobalObject);
    safe fn Lokma__throwIfChannelIsLeftOut(global: &JSGlobalObject) -> bool;
    safe fn Lokma__hasChannel() -> bool;
    safe fn Bun__deliverHeldIPCMessage(global: &JSGlobalObject, message: JSValue, fd: JSValue);
    safe fn Bun__refChannelUnlessOverridden(global: &JSGlobalObject);
    safe fn Bun__unrefChannelUnlessOverridden(global: &JSGlobalObject);
    safe fn Bun__shouldIgnoreOneDisconnectEventListener(global: &JSGlobalObject) -> bool;
}

/// The first listener opens the channel, and it keeps the process alive for as long as it has one.
fn channel_listeners_changed(cx: &mut JsScope<'_>, is_added: bool) -> JsResult<()> {
    let mut count = listener_count(cx, "disconnect")?;
    if count >= 1 && Bun__shouldIgnoreOneDisconnectEventListener(cx.global()) {
        count -= 1;
    }
    count += listener_count(cx, "message")?;
    let global = cx.global();
    if !Bun__GlobalObject__hasIPC(global) {
        return Ok(());
    }
    if is_added && Lokma__throwIfChannelIsLeftOut(global) {
        return Err(JsError::Thrown);
    }
    if is_added && count == 1 {
        bun_removable_features::removable_body!(Ipc, ReturnDefault, {
            Bun__ensureProcessIPCInitialized(global);
        });
        Bun__refChannelUnlessOverridden(global);
        release_channel_events(global);
    } else if !is_added && count == 0 {
        Bun__unrefChannelUnlessOverridden(global);
    }
    Ok(())
}

/// Opens the channel ahead of the program, unless a preload did. What arrives waits for the first listener, as if that
/// had opened it: the `Worker` of `node:cluster` adds one for 'message'.
#[unsafe(no_mangle)]
extern "C" fn Bun__Process__openChannelOfClusterWorker(global: &JSGlobalObject) {
    if bun_removable_features::is_removed(bun_removable_features::Feature::ProcessIpc) || !Lokma__hasChannel() {
        return;
    }
    let state = state(JsHeap::from_global(global)).payload_guard();
    state.holds_channel_events.set(true);
    bun_removable_features::removable_body!(Ipc, ReturnDefault, {
        Bun__ensureProcessIPCInitialized(global);
    });
}

/// `node:cluster` and `child_process` send these to each other: `{ cmd: "NODE_.." }`.
fn is_internal_message(global: &JSGlobalObject, message: JSValue) -> JsResult<bool> {
    const PREFIX: &[u8] = b"NODE_";
    if !message.is_object() {
        return Ok(false);
    }
    let command = message.get_own(global, &BunString::static_("cmd"))?;
    let Some(command) = command.filter(|it| it.is_string_literal()) else {
        return Ok(false);
    };
    let command = command.to_js_string_view(global)?;
    Ok(command.length() > PREFIX.len() && command.starts_with_ascii(PREFIX))
}

/// Whether the message waits for the first listener. `fd` is `undefined` for one without a descriptor.
pub fn hold_message(global: &JSGlobalObject, message: JSValue, fd: JSValue) -> JsResult<bool> {
    let heap = JsHeap::from_global(global);
    let state = state(heap);
    if !state.payload_guard().holds_channel_events.get() {
        return Ok(false);
    }
    let content = if fd.is_undefined() || !message.is_object() {
        message
    } else {
        let content = message.get_own(global, &BunString::static_("msg"))?;
        content.unwrap_or(JSValue::UNDEFINED)
    };
    if is_internal_message(global, content)? {
        return Ok(false);
    }
    let held = match js::held_channel_messages(state, heap) {
        Some(held) => held.to_js(),
        None => {
            let held = JSValue::create_empty_array(global, 0)?;
            let list = JsLocal::new(heap, held).downcast::<JSArray>();
            js::set_held_channel_messages(state, heap, list.expect("it was made as one"));
            held
        }
    };
    held.push(global, message)?;
    held.push(global, fd)?;
    Ok(true)
}

/// The first message that waits, with its descriptor. A list that is through is given up.
fn take_first_pair(
    global: &JSGlobalObject,
    state: State<'_>,
    held: JSValue,
) -> JsResult<Option<[JSValue; 2]>> {
    let index = state.payload_guard().next_held_message.get();
    if u64::from(index) >= held.get_length(global)? {
        js::clear_held_channel_messages(state);
        state.payload_guard().next_held_message.set(0);
        return Ok(None);
    }
    let pair = [
        held.get_index(global, index)?,
        held.get_index(global, index + 1)?,
    ];
    held.put_index(global, index, JSValue::UNDEFINED)?;
    held.put_index(global, index + 1, JSValue::UNDEFINED)?;
    state.payload_guard().next_held_message.set(index + 2);
    Ok(Some(pair))
}

fn release_channel_events(global: &JSGlobalObject) {
    let state = state(JsHeap::from_global(global)).payload_guard();
    if state.holds_channel_events.get() {
        let task = crate::Task::new::<HeldChannelEvent>(());
        global.bun_vm().event_loop().enqueue_task(task);
    }
}

/// One of the events that waited. Each is a task of its own, so ticks and microtasks run between them as they do between
/// the messages of one read.
pub struct HeldChannelEvent;

impl bun_event_loop::Taskable for HeldChannelEvent {
    const TAG: bun_event_loop::TaskTag = bun_event_loop::task_tag::HeldChannelEvent;
    type Payload = ();
    fn release_unrun((): ()) {}
    /// The listeners of `process` are those of the realm.
    fn context((): &()) -> bun_event_loop::ContextId {
        bun_event_loop::ContextId::NONE
    }
}

impl HeldChannelEvent {
    pub fn run(global: &JSGlobalObject) -> JsResult<()> {
        let heap = JsHeap::from_global(global);
        let state = state(heap);
        let next = match js::held_channel_messages(state, heap) {
            Some(held) => take_first_pair(global, state, held.to_js())?,
            None => None,
        };
        let Some([message, fd]) = next else {
            let state = state.payload_guard();
            state.holds_channel_events.set(false);
            if state.held_disconnect.replace(false) {
                emit_disconnect(global)?;
            }
            return Ok(());
        };
        release_channel_events(global);
        bun_removable_features::removable_body!(Ipc, ReturnDefault, {
            Bun__deliverHeldIPCMessage(global, message, fd);
        });
        Ok(())
    }
}

//! `process.binding("tty_wrap")`, and what `src/js/node/tty.ts` takes from native code.

use core::cell::Cell;

use bun_core::EncodedSlice;
use bun_core::tty::{self, SetAttrWhen, State};
use bun_sys::Fd;

use crate::bindgen::{self, JsHeap, JsLocal, JsPayload, JsScope, JsStructure, JsWrapper};
use crate::generated_bindgen::node_tty as generated;
use crate::generated_bindgen::node_tty::js_TTYWrap;
use crate::{JSArray, JSFunction, JSGlobalObject, JSType, JSValue, JsResult, host_fn};

unsafe extern "C" {
    safe fn Bun__JSObject__defineHiddenConstant(
        global: &JSGlobalObject,
        object: JSValue,
        name: &EncodedSlice<'_>,
        value: JSValue,
    );
}

/// `uv.h`. Some input sequences, such as a bracketed paste, only arrive in this mode.
#[cfg(windows)]
const UV_TTY_MODE_RAW_VT: i32 = 3;

/// False for a call without an argument.
pub(crate) fn isatty(fd: Option<i32>) -> bool {
    fd.is_some_and(|fd| bun_sys::isatty(Fd::from_crt(fd)))
}

/// `(columns, rows)` of the terminal behind `fd`. On Windows only the standard streams have one.
fn window_size(fd: i32) -> Option<(u16, u16)> {
    #[cfg(windows)]
    let fd = match fd {
        0 => Fd::stdin(),
        1 => Fd::stdout(),
        2 => Fd::stderr(),
        _ => return None,
    };
    #[cfg(not(windows))]
    let fd = Fd::from_crt(fd);
    bun_core::output::File::from(fd)
        .winsize()
        .map(|size| (size.col, size.row))
}

fn array_of_two<'a>(value: Option<JsLocal<'a>>) -> Option<JsLocal<'a, JSArray>> {
    value?
        .downcast::<JSArray>()
        .filter(|array| array.length() >= 2)
}

/// Stores the columns and the rows in `array`. False, and nothing stored, where `fd` has no window.
fn store_window_size<'a>(
    cx: &mut JsScope<'a>,
    fd: i32,
    array: JsLocal<'a, JSArray>,
) -> bindgen::Result<'a, bool> {
    let Some((columns, rows)) = window_size(fd) else {
        return Ok(false);
    };
    let global = cx.global();
    for (index, extent) in [columns, rows].into_iter().enumerate() {
        array.to_js().put_index(
            global,
            index as u32,
            JSValue::js_number_from_int32(extent.into()),
        )?;
    }
    Ok(true)
}

/// `setRawMode(fd, mode, state)` of `node:tty`: the `errno`, or 0. `state` is a `Uint8Array` that the
/// stream keeps, so that it restores what its own change of mode found.
pub(crate) fn set_raw_mode<'a>(
    cx: &mut JsScope<'a>,
    args: &'a [JsLocal<'a>],
) -> bindgen::Result<'a, i32> {
    let &[fd, mode, state] = args else {
        return Err(cx.heap.type_error(format_args!("Expected 3 arguments")));
    };
    if !fd.to_js().is_number() {
        return Err(cx.heap.type_error(format_args!("fd must be a number")));
    }
    let fd = fd.to_js().coerce_to_i32(cx.global())?;
    let mode = mode.to_js().coerce_to_i32(cx.global())?;
    #[cfg(windows)]
    let mode = if mode == 0 { 0 } else { UV_TTY_MODE_RAW_VT };

    let state = state.to_js();
    let buffer = (state.js_type() == JSType::Uint8Array)
        .then(|| state.as_array_buffer(cx.global()))
        .flatten();
    buffer
        .and_then(|mut buffer| {
            tty::set_mode_of_bytes(fd, mode, buffer.byte_slice_mut(), SetAttrWhen::Drain)
        })
        .ok_or_else(|| {
            cx.heap.type_error(format_args!(
                "state must be a Uint8Array of rawModeStateSize bytes"
            ))
        })
}

/// `getWindowSize(fd, size)` of `node:tty` and of the standard streams of `process`.
pub(crate) fn get_window_size<'a>(
    cx: &mut JsScope<'a>,
    args: &'a [JsLocal<'a>],
) -> bindgen::Result<'a, bool> {
    let Some(&fd) = args.first() else {
        return Err(cx.heap.type_error(format_args!(
            "getWindowSize requires 2 argument (a file descriptor)"
        )));
    };
    let fd = fd.to_js().coerce_to_i32(cx.global())?;
    let Some(array) = array_of_two(args.get(1).copied()) else {
        return Err(cx
            .heap
            .type_error(format_args!("getWindowSize requires 2 argument (an array)")));
    };
    store_window_size(cx, fd, array)
}

/// The object that `src/js/node/tty.ts` takes its functions from.
pub(crate) fn create_bun_tty_functions(cx: &mut JsScope<'_>) -> JsResult<JSValue> {
    let global = cx.global();
    let functions = JSValue::create_empty_object(global, 4);
    for (key, name, implementation) in [
        ("isatty", "isatty", generated::jsFunctionTty_isatty as _),
        ("setRawMode", "ttySetMode", generated::jsTTYSetMode as _),
        (
            "getWindowSize",
            "getWindowSize",
            generated::Process_functionInternalGetWindowSize as _,
        ),
    ] {
        let function = JSFunction::create(global, name, implementation, 0, Default::default());
        functions.put(global, key.as_bytes(), function);
    }
    let size = JSValue::js_number(tty::state_size() as f64);
    functions.put(global, b"rawModeStateSize", size);
    Ok(functions)
}

/// `process.binding("tty_wrap")`: a new object at every call.
#[unsafe(export_name = "createNodeTTYWrapObject")]
extern "C" fn create_node_tty_wrap_object(global: &JSGlobalObject) -> JSValue {
    host_fn::to_js_host_call(global, || {
        let binding = JSValue::create_empty_object(global, 2);
        let is_tty = JSFunction::create(
            global,
            "isatty",
            generated::jsFunctionTty_isatty,
            0,
            Default::default(),
        );
        binding.put(global, b"isTTY", is_tty);
        let constructor =
            host_fn::from_js_host_call_generic(global, || js_TTYWrap::get_constructor(global))?;
        let name = EncodedSlice::latin1(b"TTY");
        Bun__JSObject__defineHiddenConstant(global, binding, &name, constructor);
        Ok(binding)
    })
}

/// An instance of `process.binding("tty_wrap").TTY`.
pub(crate) struct TTYWrap {
    fd: i32,
    state: Cell<State>,
}

impl TTYWrap {
    pub(crate) fn call<'a>(heap: &JsHeap<'a>) -> bindgen::Result<'a, JsLocal<'a>> {
        Err(heap.type_error(format_args!(
            "TTYWrapConstructor cannot be called as a function"
        )))
    }

    /// The instance has the prototype of `TTY` itself, also for a subclass.
    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        _: JsStructure<'a, Self>,
        fd: Option<JsLocal<'a>>,
    ) -> bindgen::Result<'a, JsWrapper<'a, Self>> {
        let Some(fd) = fd else {
            return Err(cx
                .heap
                .type_error(format_args!("Expected at least 1 argument")));
        };
        let fd = fd.to_js().coerce_to_i32(cx.global())?;
        if fd < 0 {
            return Err(cx
                .heap
                .type_error(format_args!("fd must be a positive number")));
        }
        #[cfg(windows)]
        if bun_sys::windows::console::mode(Fd::from_crt(fd).native()).is_err() {
            return Err(cx
                .heap
                .type_error(format_args!("Failed to initialize TTY handle")));
        }
        #[cfg(not(windows))]
        if !bun_sys::isatty(Fd::from_crt(fd)) {
            return Err(cx.heap.type_error(format_args!("fd{fd} is not a tty")));
        }
        let wrap = TTYWrap {
            fd,
            state: Cell::new(State::new()),
        };
        Ok(wrap.into_js(&cx.heap))
    }

    pub(crate) fn get_window_size<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &'a [JsLocal<'a>],
    ) -> bindgen::Result<'a, bool> {
        let Some(&size) = args.first() else {
            return Err(cx
                .heap
                .type_error(format_args!("getWindowSize requires 1 argument (an array)")));
        };
        let Some(wrap) = this.as_class_ref::<TTYWrap>() else {
            return Err(cx.heap.type_error(format_args!(
                "TTY.getWindowSize expects a TTYWrapObject as this"
            )));
        };
        let Some(array) = array_of_two(Some(size)) else {
            return Err(cx
                .heap
                .type_error(format_args!("getWindowSize expects an array")));
        };
        store_window_size(cx, wrap.fd, array)
    }

    pub(crate) fn set_raw_mode<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        args: &'a [JsLocal<'a>],
    ) -> bindgen::Result<'a, i32> {
        let Some(&mode) = args.first() else {
            return Err(cx
                .heap
                .type_error(format_args!("setRawMode requires 1 argument (a number)")));
        };
        let Some(wrap) = this.as_class_ref::<TTYWrap>() else {
            return Err(cx.heap.type_error(format_args!(
                "TTY.setRawMode expects a TTYWrapObject as this"
            )));
        };
        if !mode.to_js().is_number() {
            return Err(cx.heap.type_error(format_args!("mode must be a number")));
        }
        let mode = mode.to_js().coerce_to_i32(cx.global())?;
        let mut state = wrap.state.get();
        let errno = state.set_mode_number(wrap.fd, mode, SetAttrWhen::Drain);
        wrap.state.set(state);
        Ok(errno)
    }
}

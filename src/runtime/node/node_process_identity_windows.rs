//! `process` has none of these functions on Windows. The schema has one form for every platform, so each says so itself.

use bun_jsc::ErrorCode;
use bun_jsc::bindgen::{Error, JsHeap, JsLocal, JsScope, Result};

fn unavailable<'a>(heap: &JsHeap<'a>, name: &str) -> Error<'a> {
    let message = format_args!(
        "The feature process.{name} is unavailable on the current platform, which is being used to run Node.js"
    );
    heap.error_with_code(ErrorCode::FEATURE_UNAVAILABLE_ON_PLATFORM, message)
}

pub(crate) fn getuid<'a>(heap: &JsHeap<'a>) -> Result<'a, u32> {
    Err(unavailable(heap, "getuid"))
}

pub(crate) fn geteuid<'a>(heap: &JsHeap<'a>) -> Result<'a, u32> {
    Err(unavailable(heap, "geteuid"))
}

pub(crate) fn getgid<'a>(heap: &JsHeap<'a>) -> Result<'a, u32> {
    Err(unavailable(heap, "getgid"))
}

pub(crate) fn getegid<'a>(heap: &JsHeap<'a>) -> Result<'a, u32> {
    Err(unavailable(heap, "getegid"))
}

pub(crate) fn getgroups<'a>(cx: &mut JsScope<'a>) -> Result<'a, JsLocal<'a>> {
    Err(unavailable(&cx.heap, "getgroups"))
}

pub(crate) fn setuid<'a>(cx: &mut JsScope<'a>, _: JsLocal<'a>) -> Result<'a, i32> {
    Err(unavailable(&cx.heap, "setuid"))
}

pub(crate) fn seteuid<'a>(cx: &mut JsScope<'a>, _: JsLocal<'a>) -> Result<'a, i32> {
    Err(unavailable(&cx.heap, "seteuid"))
}

pub(crate) fn setgid<'a>(cx: &mut JsScope<'a>, _: JsLocal<'a>) -> Result<'a, i32> {
    Err(unavailable(&cx.heap, "setgid"))
}

pub(crate) fn setegid<'a>(cx: &mut JsScope<'a>, _: JsLocal<'a>) -> Result<'a, i32> {
    Err(unavailable(&cx.heap, "setegid"))
}

pub(crate) fn setgroups<'a>(cx: &mut JsScope<'a>, _: JsLocal<'a>) -> Result<'a, i32> {
    Err(unavailable(&cx.heap, "setgroups"))
}

pub(crate) fn initgroups<'a>(
    cx: &mut JsScope<'a>,
    _: JsLocal<'a>,
    _: JsLocal<'a>,
) -> Result<'a, ()> {
    Err(unavailable(&cx.heap, "initgroups"))
}

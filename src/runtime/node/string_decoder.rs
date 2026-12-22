//! `write`, `end` and `text` of `node:string_decoder`. The engine glue makes the class and its
//! getters, and keeps a [`StringDecoder`] in each instance.

use bun_jsc::bindgen::{JsHeap, JsLocal, JsScope};
use bun_jsc::{JSGlobalObject, JSString, JSValue, JsResult};
use bun_node_buffer::Parts;

use crate::node::Encoding;
use crate::node::node_buffer::{
    encoding_from_byte, encoding_named, invalid_arg_type, invalid_this, is_detached,
    not_enough_arguments, unknown_encoding, view_of,
};
use crate::webcore::encoding;

mod engine {
    use core::ptr::NonNull;

    use bun_jsc::{JSGlobalObject, JSValue, JsResult, call_check_slow};
    use bun_node_buffer::StringDecoder;

    unsafe extern "C" {
        /// The state inside `this`, or inside the decoder that `StringDecoder.call(this)` hung on it.
        /// Null if there is neither. The engine keeps its object alive for the call.
        safe fn JSStringDecoder__state(
            global: &JSGlobalObject,
            this: JSValue,
        ) -> *mut StringDecoder;
    }

    /// Where the state of one decoder is, for the length of the host call that asked.
    pub(super) struct State(NonNull<StringDecoder>);

    impl State {
        pub(super) fn of(global: &JSGlobalObject, this: JSValue) -> JsResult<Option<Self>> {
            let state = call_check_slow(global, || JSStringDecoder__state(global, this))?;
            Ok(NonNull::new(state).map(Self))
        }

        /// Runs `step` on a copy of the state and stores it back, so no reference into the object
        /// exists. The pointer is valid and aligned: it came from the glue in this host call, which
        /// keeps the object alive until it returns.
        pub(super) fn update<R>(&self, step: impl FnOnce(&mut StringDecoder) -> R) -> R {
            let mut decoder = unsafe { self.0.read() };
            let result = step(&mut decoder);
            unsafe { self.0.write(decoder) };
            result
        }
    }
}

fn encoding_of(global: &JSGlobalObject, value: JSValue) -> JsResult<Encoding> {
    if value.is_undefined_or_null() {
        return Ok(Encoding::Utf8);
    }
    let name = value.to_js_string_view(global)?;
    match encoding_named(&name) {
        Some(encoding) if value.is_string_literal() => Ok(encoding),
        _ => Err(unknown_encoding(global, &name)),
    }
}

/// What `new StringDecoder(value)` decodes: the number of a `BufferEncodingType`, or -1 with an
/// exception pending. The engine glue calls it.
#[unsafe(no_mangle)]
extern "C" fn Bun__StringDecoder__encoding(global: &JSGlobalObject, value: JSValue) -> i32 {
    match encoding_of(global, value) {
        Ok(encoding) => encoding as i32,
        Err(bun_jsc::JsError::OutOfMemory) => {
            let _ = global.throw_out_of_memory();
            -1
        }
        Err(_) => -1,
    }
}

fn state_of(global: &JSGlobalObject, this: JSValue, method: &str) -> JsResult<engine::State> {
    match engine::State::of(global, this)? {
        Some(state) => Ok(state),
        None => Err(invalid_this(global, "StringDecoder", method)),
    }
}

/// Each piece is decoded by itself, and the strings are joined.
fn decode(global: &JSGlobalObject, parts: &Parts, input: &[u8], byte: u8) -> JsResult<JSValue> {
    let chosen = encoding_from_byte(byte);
    let heap = JsHeap::from_global(global);
    let empty = JSValue::js_empty_string(global);
    let mut strings = [empty; 3];
    let mut count = 0;
    for part in parts.iter() {
        strings[count] = encoding::to_string(part.bytes(input), global, chosen)?;
        count += 1;
    }
    if count < 2 {
        return Ok(strings[0]);
    }
    let string = |value: JSValue| {
        JsLocal::new(heap, value)
            .downcast::<JSString>()
            .ok_or_else(|| global.throw_out_of_memory())
    };
    let joined = heap.concat_strings([
        string(strings[0])?,
        string(strings[1])?,
        string(strings[2])?,
    ])?;
    Ok(joined.to_js())
}

#[derive(Clone, Copy)]
enum Step {
    Write,
    End,
}

/// Runs one step on the bytes of `view_value` from `start` on, or on none.
fn run(
    global: &JSGlobalObject,
    state: &engine::State,
    view_value: Option<JSValue>,
    start: usize,
    step: Step,
) -> JsResult<JSValue> {
    let view = view_value.and_then(|value| view_of(global, value));
    let copy;
    let bytes: &[u8] = match &view {
        None => &[],
        Some(view) if view.shared => {
            let Some(owned) = view.try_copy_bytes() else {
                return Err(global.throw_out_of_memory());
            };
            copy = owned;
            &copy
        }
        Some(view) => view.byte_slice(),
    };
    let input = &bytes[start.min(bytes.len())..];
    let (parts, encoding) = state.update(|decoder| {
        let parts = match step {
            Step::Write => decoder.write(input),
            Step::End => decoder.end(input),
        };
        (parts, decoder.encoding)
    });
    decode(global, &parts, input, encoding)
}

fn expected_uint8array(global: &JSGlobalObject, value: JSValue) -> JsResult<()> {
    if view_of(global, value).is_none() || is_detached(global, value) {
        return Err(global.throw_type_error(format_args!("Expected Uint8Array")));
    }
    Ok(())
}

pub(crate) fn write<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    args: &'a [JsLocal<'a>],
) -> JsResult<JSValue> {
    let global = cx.global();
    let state = state_of(global, this_value.to_js(), "write")?;
    let Some(buffer) = args.first().map(|value| value.to_js()) else {
        return Err(not_enough_arguments(global));
    };
    if view_of(global, buffer).is_none() || is_detached(global, buffer) {
        if buffer.is_string_literal() {
            return Ok(buffer);
        }
        return Err(invalid_arg_type(
            global,
            "buf",
            "Buffer, TypedArray, or DataView",
            buffer,
        ));
    }
    run(global, &state, Some(buffer), 0, Step::Write)
}

pub(crate) fn end<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    args: &'a [JsLocal<'a>],
) -> JsResult<JSValue> {
    let global = cx.global();
    let state = state_of(global, this_value.to_js(), "end")?;
    let buffer = args.first().map(|value| value.to_js());
    if let Some(buffer) = buffer {
        expected_uint8array(global, buffer)?;
    }
    run(global, &state, buffer, 0, Step::End)
}

pub(crate) fn text<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    args: &'a [JsLocal<'a>],
) -> JsResult<JSValue> {
    let global = cx.global();
    let state = state_of(global, this_value.to_js(), "text")?;
    let [buffer, offset, ..] = args else {
        return Err(not_enough_arguments(global));
    };
    let buffer = buffer.to_js();
    expected_uint8array(global, buffer)?;
    let offset = bun_node_buffer::to_int32(offset.to_js().to_number(global)?);
    let byte_length = view_of(global, buffer).map_or(0, |view| view.byte_len);
    match usize::try_from(offset) {
        Ok(offset) if offset <= byte_length => {
            run(global, &state, Some(buffer), offset, Step::Write)
        }
        _ => Ok(JSValue::js_empty_string(global)),
    }
}

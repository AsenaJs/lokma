//! `buf.fill(value, offset, end, encoding)`

use bun_jsc::{ArrayBuffer, JSGlobalObject, JSValue, JsResult};
use bun_node_buffer::{repeat_prefix, to_int32};

use crate::node::Encoding;

use super::errors;
use super::{
    Args, MAX_LENGTH, optional_encoding, receiver, to_number, validate_integer, view_now, view_of,
};

pub(super) fn fill(global: &JSGlobalObject, this: JSValue, args: Args) -> JsResult<JSValue> {
    let (this, view) = receiver(global, this, "fill")?;
    let value = args.get(0);
    let limit = view.byte_len;
    let mut offset_value = args.get(1);
    let mut end_value = args.get(2);
    let mut encoding_value = args.get(3);

    if value.is_string() {
        if offset_value.is_undefined() || offset_value.is_string() {
            encoding_value = offset_value;
            offset_value = JSValue::UNDEFINED;
            end_value = JSValue::UNDEFINED;
        } else if end_value.is_string() {
            encoding_value = end_value;
            end_value = JSValue::UNDEFINED;
        }
    }

    let chosen = if value.is_string() {
        optional_encoding(global, encoding_value)?
    } else {
        Encoding::Utf8
    };

    let mut offset = 0;
    let mut end = limit;
    if !offset_value.is_undefined() {
        offset = validate_integer(global, offset_value, "offset", 0.0, MAX_LENGTH)? as usize;
        if !end_value.is_undefined() {
            end = validate_integer(global, end_value, "end", 0.0, limit as f64)? as usize;
        }
    }
    if offset >= end {
        return Ok(this);
    }

    enum Source<'a> {
        Text(bun_jsc::JSStringView<'a>),
        View,
        Byte(u8),
    }
    let source = if value.is_string() {
        Source::Text(value.to_js_string_view(global)?)
    } else if let Some(source) = view_of(global, value) {
        if source.byte_len == 0 {
            return Err(global
                .err(
                    bun_jsc::ErrorCode::INVALID_ARG_VALUE,
                    format_args!("Buffer cannot be empty"),
                )
                .throw());
        }
        Source::View
    } else {
        Source::Byte(to_int32(to_number(global, value)?) as u8)
    };

    let mut view = view_now(global, this);
    let bytes = view.byte_slice_mut();
    let offset = offset.min(bytes.len());
    let end = end.min(bytes.len());
    if offset >= end {
        return Ok(this);
    }
    let out = &mut bytes[offset..end];

    match source {
        Source::Text(text) => {
            if text.is_empty() {
                out.fill(0);
            } else if !crate::node::buffer::fill(&text.to_encoded_slice(), out, chosen) {
                return Err(errors::invalid_arg_value(global, "value", value));
            }
        }
        Source::View => repeat_view(out, &view_now(global, value)),
        Source::Byte(byte) => out.fill(byte),
    }
    Ok(this)
}

/// Fills `out` with the bytes of `source`, over and over. The two can be of the same memory:
/// `source` has `byte_len` bytes at `ptr` and `out` is `out.len()` writable bytes, `seed` is at most
/// both, and `copy` allows them to overlap.
fn repeat_view(out: &mut [u8], source: &ArrayBuffer) {
    let seed = source.byte_len.min(out.len());
    unsafe { core::ptr::copy(source.ptr, out.as_mut_ptr(), seed) };
    repeat_prefix(out, seed);
}

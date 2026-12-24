//! Strings from buffers and into buffers: `toString`, `write`, their `*Slice` and `*Write` forms,
//! `slice` and `inspect`.

use bun_core::EncodedSlice;
use bun_core::string::WTF_STRING_MAX_LENGTH;
use bun_jsc::{EncodedSliceJsc as _, JSGlobalObject, JSValue, JsError, JsResult, StringJsc as _};
use bun_node_buffer::{adjust_slice_offset, inspect_bytes};

use crate::node::Encoding;
use crate::webcore::encoding::{self, dispatch_encoding};

use super::construct::copy_of;
use super::engine;
use super::errors;
use super::{
    Args, encoding_from_byte, is_detached, parse_encoding, receiver, to_length, to_number,
    validate_integer, view_now, view_of,
};

fn empty_string(global: &JSGlobalObject) -> JsResult<JSValue> {
    Ok(JSValue::js_empty_string(global))
}

/// The bytes as a string, or as a new `Buffer` for [`Encoding::Buffer`].
pub(crate) fn bytes_to_value(
    global: &JSGlobalObject,
    bytes: &[u8],
    chosen: Encoding,
) -> JsResult<JSValue> {
    if bytes.is_empty() {
        return empty_string(global);
    }
    let limit = match chosen {
        Encoding::Hex => WTF_STRING_MAX_LENGTH / 2,
        Encoding::Base64 | Encoding::Base64url => (WTF_STRING_MAX_LENGTH / 4) * 3,
        Encoding::Latin1 | Encoding::Ascii => WTF_STRING_MAX_LENGTH,
        _ => i32::MAX as usize,
    };
    if bytes.len() > limit {
        return Err(global.throw_string_too_long());
    }
    match chosen {
        Encoding::Buffer => copy_of(global, bytes),
        Encoding::Latin1 if bytes.len() <= 64 * 1024 => {
            Ok(EncodedSlice::latin1(bytes).to_js(global))
        }
        Encoding::Latin1 | Encoding::Ascii | Encoding::Ucs2 | Encoding::Utf16le => {
            let string = encoding::to_bun_string(bytes, chosen);
            if string.is_dead() {
                return Err(global.throw_memory_allocation_failed());
            }
            let value = string.into_js(global)?;
            Ok(match chosen {
                Encoding::Ucs2 | Encoding::Utf16le => bun_jsc::bun_string_jsc::widened(global, value),
                _ => value,
            })
        }
        Encoding::Utf8 | Encoding::Base64 | Encoding::Base64url | Encoding::Hex => {
            encoding::to_string(bytes, global, chosen)
        }
    }
}

/// `length` bytes at `offset` of the view `this` still is, clamped to what is there now.
fn range_to_string(
    global: &JSGlobalObject,
    this: JSValue,
    offset: usize,
    length: usize,
    chosen: Encoding,
) -> JsResult<JSValue> {
    let view = view_now(global, this);
    let bytes = view.byte_slice();
    let offset = offset.min(bytes.len());
    let bytes = &bytes[offset..offset + length.min(bytes.len() - offset)];
    if view.shared && chosen == Encoding::Utf8 {
        let mut copy = Vec::new();
        if copy.try_reserve_exact(bytes.len()).is_err() {
            return Err(global.throw_out_of_memory());
        }
        copy.extend_from_slice(bytes);
        return bytes_to_value(global, &copy, chosen);
    }
    bytes_to_value(global, bytes, chosen)
}

/// `buf.toString(encoding, start, end)`
pub(super) fn to_string(global: &JSGlobalObject, this: JSValue, args: Args) -> JsResult<JSValue> {
    let (this, view) = receiver(global, this, "toString")?;
    let byte_length = view.byte_len;
    if byte_length == 0 {
        return empty_string(global);
    }
    let mut chosen = Encoding::Utf8;
    if args.count() == 0 {
        return range_to_string(global, this, 0, byte_length, chosen);
    }
    if !args.get(0).is_undefined() {
        chosen = parse_encoding(global, args.get(0), false)?;
    }

    let start = to_number(global, args.get(1))?;
    let start = if !(start >= 0.0) {
        0
    } else if start > byte_length as f64 {
        return empty_string(global);
    } else {
        start as usize
    };
    let mut end = byte_length;
    if !args.get(2).is_undefined() {
        end = end.min(to_length(global, args.get(2))?);
    }
    if end <= start {
        return empty_string(global);
    }
    range_to_string(global, this, start, end - start, chosen)
}

/// `validateOffset` of `lib/buffer.js`'s native `*Slice` and `*Write`.
fn array_index(global: &JSGlobalObject, value: JSValue, default: usize) -> JsResult<usize> {
    if value.is_undefined() {
        return Ok(default);
    }
    let index = to_number(global, value)? as i64;
    match usize::try_from(index) {
        Ok(index) => Ok(index),
        Err(_) => Err(errors::index_out_of_range(global)),
    }
}

/// `buf.hexSlice(start, end)` and its kind.
pub(super) fn slice_of<const ENCODING: u8>(
    global: &JSGlobalObject,
    this: JSValue,
    args: Args,
) -> JsResult<JSValue> {
    let Some(view) = view_of(global, this) else {
        return errors::type_error(global, format_args!("Expected ArrayBufferView"));
    };
    let length = view.byte_len;
    if length == 0 {
        return empty_string(global);
    }
    let start = array_index(global, args.get(0), 0)?;
    let end = array_index(global, args.get(1), length)?;
    if start >= end {
        return empty_string(global);
    }
    if end > length {
        return Err(errors::index_out_of_range(global));
    }
    range_to_string(
        global,
        this,
        start,
        end - start,
        encoding_from_byte(ENCODING),
    )
}

/// Encodes `text` into the `length` bytes at `offset` of `this`, and returns how many it wrote.
fn write_into(
    global: &JSGlobalObject,
    this: JSValue,
    text: &bun_core::String,
    offset: usize,
    length: usize,
    chosen: Encoding,
) -> JsResult<JSValue> {
    if text.is_empty() {
        return Ok(JSValue::js_number(0.0));
    }
    let mut view = view_now(global, this);
    let bytes = view.byte_slice_mut();
    let offset = offset.min(bytes.len());
    let length = length.min(bytes.len() - offset);
    let out = &mut bytes[offset..offset + length];
    let chosen = match chosen {
        Encoding::Ascii => Encoding::Latin1,
        Encoding::Ucs2 => Encoding::Utf16le,
        other => other,
    };
    let written = if text.is_8bit() {
        encoding::write_latin1(text.latin1(), out, chosen as u8)
    } else {
        let units = text.utf16();
        dispatch_encoding!(chosen, |E| encoding::write_u16::<E, false>(units, out))
    };
    Ok(JSValue::js_number(written as f64))
}

/// `utf8Write`, `latin1Write` and `asciiWrite`, which check their bounds as `lib/internal/buffer.js`
/// does.
pub(super) fn strict_write<const ENCODING: u8>(
    global: &JSGlobalObject,
    this: JSValue,
    args: Args,
) -> JsResult<JSValue> {
    if view_of(global, this).is_none() {
        return errors::type_error(global, format_args!("Expected ArrayBufferView"));
    }
    let string = args.get(0);
    let offset = match args.get(1) {
        value if value.is_undefined() => 0.0,
        value => to_number(global, value)?,
    };
    let length = match args.get(2) {
        value if value.is_undefined() => None,
        value => Some(to_number(global, value)?),
    };

    let byte_length = view_now(global, this).byte_len;
    let offset_is_nan = offset.is_nan();
    if !offset_is_nan && (offset < 0.0 || offset > byte_length as f64) {
        return Err(errors::buffer_out_of_bounds(global, Some("offset")));
    }
    let start = if offset_is_nan { 0 } else { offset as usize };
    let max = match length {
        None if offset_is_nan => 0,
        None => byte_length - start,
        Some(length) => {
            if !offset_is_nan && (length < 0.0 || length > byte_length as f64 - offset) {
                return Err(errors::buffer_out_of_bounds(global, Some("length")));
            }
            let whole = if length < 0.0 { 0 } else { length as usize };
            whole.min(byte_length - start)
        }
    };

    if !string.is_string_literal() {
        return Err(global
            .err(
                bun_jsc::ErrorCode::INVALID_ARG_TYPE,
                format_args!("argument must be a string"),
            )
            .throw());
    }
    let text = string.to_js_string_view(global)?;
    write_into(
        global,
        this,
        &text,
        start,
        max,
        encoding_from_byte(ENCODING),
    )
}

/// `base64Write`, `base64urlWrite`, `hexWrite` and `ucs2Write`: a `length` past the end clamps.
pub(super) fn clamping_write<const ENCODING: u8>(
    global: &JSGlobalObject,
    this: JSValue,
    args: Args,
) -> JsResult<JSValue> {
    if view_of(global, this).is_none() {
        return errors::type_error(global, format_args!("Expected ArrayBufferView"));
    }
    let string = args.get(0);
    let offset_value = args.get(1);
    let length_value = args.get(2);
    if !string.is_string_literal() {
        return Err(global
            .err(
                bun_jsc::ErrorCode::INVALID_ARG_TYPE,
                format_args!("argument must be a string"),
            )
            .throw());
    }

    let offset = array_index(global, offset_value, 0)?;
    if offset_value.is_object() && is_detached(global, this) {
        return errors::type_error(global, format_args!("ArrayBufferView is detached"));
    }
    let mut byte_length = view_now(global, this).byte_len;
    if offset > byte_length {
        return Err(errors::buffer_out_of_bounds(global, Some("offset")));
    }

    let max = array_index(global, length_value, byte_length - offset)?;
    if length_value.is_object() {
        if is_detached(global, this) {
            return errors::type_error(global, format_args!("ArrayBufferView is detached"));
        }
        byte_length = view_now(global, this).byte_len;
    }
    let max = max.min(byte_length.saturating_sub(offset));
    if max == 0 {
        return Ok(JSValue::js_number(0.0));
    }
    let text = string.to_js_string_view(global)?;
    write_into(
        global,
        this,
        &text,
        offset,
        max,
        encoding_from_byte(ENCODING),
    )
}

fn validate_string(global: &JSGlobalObject, value: JSValue) -> JsResult<()> {
    if value.is_string_literal() {
        return Ok(());
    }
    Err(errors::invalid_arg_type(global, "string", "string", value))
}

/// `buf.write(string, offset, length, encoding)`
pub(super) fn write(global: &JSGlobalObject, this: JSValue, args: Args) -> JsResult<JSValue> {
    let (this, view) = receiver(global, this, "write")?;
    let string = args.get(0);
    let offset_value = args.get(1);
    let length_value = args.get(2);
    let mut encoding_value = args.get(3);
    let byte_length = view.byte_len;

    if offset_value.is_undefined() {
        validate_string(global, string)?;
        let text = string.to_js_string_view(global)?;
        return write_into(global, this, &text, 0, byte_length, Encoding::Utf8);
    }

    let offset;
    let mut length;
    if length_value.is_undefined() && offset_value.is_string_literal() {
        let text = string.to_js_string_view(global)?;
        let chosen = parse_encoding(global, offset_value, false)?;
        if is_detached(global, this) {
            return errors::type_error(global, format_args!("ArrayBufferView is detached"));
        }
        let byte_length = view_now(global, this).byte_len;
        return write_into(global, this, &text, 0, byte_length, chosen);
    } else {
        let max = byte_length as f64;
        offset = validate_integer(global, offset_value, "offset", 0.0, max)? as usize;
        let remaining = byte_length - offset;
        if length_value.is_undefined() {
            length = remaining;
        } else if length_value.is_string_literal() {
            encoding_value = length_value;
            length = remaining;
        } else {
            length = validate_integer(global, length_value, "length", 0.0, max)? as usize;
            length = length.min(remaining);
        }
    }

    validate_string(global, string)?;
    let text = string.to_js_string_view(global)?;
    if !encoding_value.to_boolean() {
        return write_into(global, this, &text, offset, length, Encoding::Utf8);
    }
    let chosen = parse_encoding(global, encoding_value, false)?;
    if is_detached(global, this) {
        return errors::type_error(global, format_args!("ArrayBufferView is detached"));
    }
    let current = view_now(global, this).byte_len;
    if offset >= current {
        return Ok(JSValue::js_number(0.0));
    }
    write_into(
        global,
        this,
        &text,
        offset,
        length.min(current - offset),
        chosen,
    )
}

/// `buf.slice(start, end)` and `buf.subarray(start, end)`, which share the memory.
pub(super) fn slice(global: &JSGlobalObject, this: JSValue, args: Args) -> JsResult<JSValue> {
    let (this, view) = receiver(global, this, "slice")?;
    let byte_length = view.byte_len;
    let byte_offset = this.get_array_buffer_view_byte_offset();

    let position = |index: usize, default: usize| -> JsResult<usize> {
        let value = args.get(index);
        if value.is_undefined() {
            return Ok(default);
        }
        Ok(adjust_slice_offset(to_number(global, value)?, byte_length))
    };
    let start = position(0, 0)?;
    let end = position(1, byte_length)?;

    if is_detached(global, this) {
        return errors::type_error(global, format_args!("Buffer is detached"));
    }
    engine::over_view(global, this, byte_offset + start, end.saturating_sub(start))
}

/// `buf.inspect(recurseTimes, context)`
pub(super) fn inspect(global: &JSGlobalObject, this: JSValue, args: Args) -> JsResult<JSValue> {
    let (this, view) = receiver(global, this, "inspect")?;
    let context = args.get(1);
    let data = view.byte_slice();
    let max = engine::inspect_max_bytes(global);
    let has_data = !data.is_empty();
    let mut any = max.min(data.len() as f64) as usize > 0;
    let mut out = inspect_bytes(data, max);

    if context.to_boolean() {
        let show_hidden = if context.is_object() {
            context.get(global, b"showHidden")?
        } else {
            None
        };
        let include_dont_enum = show_hidden.is_some_and(|value| value.to_boolean());
        let properties = engine::own_properties(global, this, include_dont_enum)?;
        let count = properties.get_length(global)? / 2;
        if count > 0 {
            any = true;
            if has_data {
                out.push(b',');
            }
            out.push(b' ');
            for i in 0..u32::try_from(count).unwrap_or(0) {
                if i > 0 {
                    out.extend_from_slice(b", ");
                }
                let name = properties.get_index(global, 2 * i)?.to_bun_string(global)?;
                out.extend_from_slice(&name.to_utf8());
                out.extend_from_slice(b": ");
                let key = properties.get_index(global, 2 * i + 1)?;
                let value = engine::property(global, this, key)?;
                let inspected = crate::api::bun_object::bun_inspect_singleline(global, value);
                if global.has_exception() {
                    return Err(JsError::Thrown);
                }
                out.extend_from_slice(&inspected.to_utf8());
            }
        }
    }
    if !any {
        out.push(b' ');
    }
    out.push(b'>');
    bun_core::String::clone_utf8(&out).into_js(global)
}

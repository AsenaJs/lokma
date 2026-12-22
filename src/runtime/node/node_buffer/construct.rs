//! `new Buffer(..)` and the functions of the constructor.

use core::sync::atomic::Ordering;

use bun_core::strings;
use bun_jsc::bindgen::{JsHeap, JsLocal};
use bun_jsc::{
    JSArrayBuffer, JSGlobalObject, JSType, JSValue, JsError, JsResult, MarkedArgumentBuffer,
};
use bun_node_buffer::to_int32;

use crate::node::Encoding;
use crate::webcore::encoding;

use super::engine;
use super::errors;
use super::fill::repeat_view;
use super::{
    Args, MAX_LENGTH, MAX_SAFE_INTEGER, encoding_named, is_detached, optional_encoding, to_length,
    to_number, uint8array_of, validate_integer, validate_number, view_now, view_of,
};

fn empty(global: &JSGlobalObject) -> JsResult<JSValue> {
    engine::uninitialized(global, 0).map(|new| new.buffer)
}

/// A new `Buffer` with a copy of `bytes`.
pub(super) fn copy_of(global: &JSGlobalObject, bytes: &[u8]) -> JsResult<JSValue> {
    let mut new = engine::uninitialized(global, bytes.len())?;
    new.write(0, bytes);
    Ok(new.buffer)
}

fn size_argument(global: &JSGlobalObject, value: JSValue) -> JsResult<usize> {
    validate_number(global, value, "size", 0.0, MAX_LENGTH)?;
    to_length(global, value)
}

pub(super) fn alloc(global: &JSGlobalObject, args: Args) -> JsResult<JSValue> {
    let length = size_argument(global, args.get(0))?;
    if length == 0 {
        return empty(global);
    }
    if args.count() <= 1 {
        return engine::zeroed(global, length);
    }

    let buffer = engine::zeroed(global, length)?;
    let value = args.get(1);
    if value.is_string_literal() {
        let encoding = if args.count() > 2 {
            optional_encoding(global, args.get(2))?
        } else {
            Encoding::Utf8
        };
        let text = value.to_js_string_view(global)?;
        if !text.is_empty() {
            let mut view = view_now(global, buffer);
            if !crate::node::buffer::fill(&text.to_encoded_slice(), view.byte_slice_mut(), encoding)
            {
                return Err(errors::invalid_arg_value(global, "value", value));
            }
        }
    } else if let Some(source) = view_of(global, value) {
        if source.byte_len == 0 {
            return Err(errors::invalid_arg_value(global, "value", value));
        }
        let mut view = view_now(global, buffer);
        let end = view.byte_len;
        repeat_view(&source, &mut view, 0, end);
    } else {
        let byte = to_int32(to_number(global, value)?) as u8;
        view_now(global, buffer).byte_slice_mut().fill(byte);
    }
    Ok(buffer)
}

/// `allocUnsafe`, `allocUnsafeSlow` and `SlowBuffer`.
pub(super) fn alloc_unsafe(global: &JSGlobalObject, args: Args) -> JsResult<JSValue> {
    let length = size_argument(global, args.get(0))?;
    let mut new = engine::uninitialized(global, length)?;
    if crate::cli::arguments::Bun__Node__ZeroFillBuffers.load(Ordering::Relaxed) {
        new.zero_from(0);
    }
    Ok(new.buffer)
}

fn base64_byte_length(text: &bun_core::String) -> usize {
    let mut length = text.length();
    let is_padding = |i: usize| {
        if text.is_8bit() {
            text.latin1()[i] == b'='
        } else {
            text.utf16()[i] == u16::from(b'=')
        }
    };
    if is_padding(length - 1) {
        length -= 1;
        if length > 1 && is_padding(length - 1) {
            length -= 1;
        }
    }
    (length * 3) >> 2
}

fn utf8_byte_length(text: &bun_core::String) -> usize {
    if text.is_8bit() {
        strings::element_length_latin1_into_utf8(text.latin1())
    } else {
        strings::element_length_utf16_into_utf8(text.utf16())
    }
}

/// `Buffer.byteLength` of a string. Only base64 and UTF-8 read the characters, so only they make the
/// engine flatten a rope.
fn string_byte_length(
    global: &JSGlobalObject,
    value: JSValue,
    encoding: Encoding,
) -> JsResult<usize> {
    let string = value.to_js_string(global)?;
    let length = string.length();
    Ok(match encoding {
        Encoding::Ucs2 | Encoding::Utf16le => length * 2,
        Encoding::Latin1 | Encoding::Ascii | Encoding::Buffer => length,
        Encoding::Hex => length >> 1,
        Encoding::Base64 | Encoding::Base64url if length == 0 => 0,
        Encoding::Base64 | Encoding::Base64url => base64_byte_length(&*string.view(global)?),
        Encoding::Utf8 => utf8_byte_length(&*string.view(global)?),
    })
}

pub(super) fn byte_length(global: &JSGlobalObject, args: Args) -> JsResult<JSValue> {
    let value = args.get(0);
    let mut encoding = Encoding::Utf8;
    if args.count() > 1 && args.get(1).is_string_literal() {
        let name = args.get(1).to_js_string_view(global)?;
        encoding = encoding_named(&name).unwrap_or(encoding);
    }
    let length = if value.is_string_literal() {
        string_byte_length(global, value, encoding)?
    } else if let Some(buffer) = value.as_array_buffer(global) {
        buffer.byte_len
    } else {
        return Err(errors::invalid_arg_type(
            global,
            "string",
            "string or an instance of Buffer or ArrayBuffer",
            value,
        ));
    };
    Ok(JSValue::js_number(length as f64))
}

/// `Buffer.compare(buf1, buf2)`
pub(super) fn compare(global: &JSGlobalObject, args: Args) -> JsResult<JSValue> {
    let first = args.get(0);
    let Some(a) = view_of(global, first) else {
        return Err(errors::invalid_arg_instance(
            global,
            "buf1",
            "Buffer or Uint8Array",
            first,
        ));
    };
    let second = args.get(1);
    let Some(b) = view_of(global, second) else {
        return Err(errors::invalid_arg_instance(
            global,
            "buf2",
            "Buffer or Uint8Array",
            second,
        ));
    };
    Ok(JSValue::js_number(f64::from(
        a.byte_slice().cmp(b.byte_slice()) as i8,
    )))
}

pub(super) fn concat(global: &JSGlobalObject, args: Args) -> JsResult<JSValue> {
    if args.count() < 1 {
        return empty(global);
    }
    let list = args.get(0);
    if !engine::is_array(global, list)? {
        return Err(errors::invalid_arg_instance(global, "list", "Array", list));
    }
    let total = args.get(1);

    let count = list.get_length(global)?;
    let count = match u32::try_from(count) {
        Ok(count) if count <= u32::MAX / 8 => count,
        _ => return Err(global.throw_out_of_memory()),
    };
    if count == 0 {
        return empty(global);
    }
    let elements = MarkedArgumentBuffer::new(|elements| -> JsResult<JSValue> {
        for i in 0..count {
            elements.append(list.get_index(global, i)?);
        }
        elements.construct_array(global)
    })?;

    let mut available = 0usize;
    for i in 0..count {
        let element = elements.get_index(global, i)?;
        let Some(view) = uint8array_of(global, element) else {
            return Err(errors::invalid_arg_instance(
                global,
                &format!("list[{i}]"),
                "Buffer or Uint8Array",
                element,
            ));
        };
        if is_detached(global, element) {
            return errors::type_error(global, format_args!("ArrayBufferView is detached"));
        }
        available = available.saturating_add(view.byte_len);
    }

    let mut length = available;
    if !total.is_undefined() {
        let Some(number) = total.get_number() else {
            return Err(errors::invalid_arg_type(global, "length", "number", total));
        };
        if !number.is_finite() || number.trunc() != number {
            return Err(errors::out_of_range_number(
                global,
                "length",
                format_args!("an integer"),
                number,
            ));
        }
        if number < 0.0 || number > MAX_LENGTH {
            return Err(errors::not_between(
                global, "length", 0.0, MAX_LENGTH, number,
            ));
        }
        length = number as usize;
    }

    if length == 0 {
        return empty(global);
    }
    if length as f64 > MAX_LENGTH {
        return Err(global.throw_value(global.create_range_error_instance(format_args!(
            "JavaScriptCore typed arrays are currently limited to {MAX_LENGTH} bytes. To use an array this large, use an ArrayBuffer instead. If this is causing issues for you, please file an issue in Bun's GitHub repository."
        ))));
    }

    if length > available {
        let buffer = engine::zeroed(global, length)?;
        let mut view = view_now(global, buffer);
        let target = view.byte_slice_mut();
        for_each_piece(global, elements, count, length, |at, piece| {
            target[at..at + piece.len()].copy_from_slice(piece);
        })?;
        Ok(buffer)
    } else {
        let mut new = engine::uninitialized(global, length)?;
        let filled = for_each_piece(global, elements, count, length, |at, piece| {
            new.write(at, piece);
        })?;
        new.zero_from(filled);
        Ok(new.buffer)
    }
}

/// Hands `put` the bytes of the first `count` elements and where each piece goes, up to `length`
/// bytes in all. Returns how many bytes that were.
fn for_each_piece(
    global: &JSGlobalObject,
    elements: JSValue,
    count: u32,
    length: usize,
    mut put: impl FnMut(usize, &[u8]),
) -> JsResult<usize> {
    let mut filled = 0;
    for i in 0..count {
        if filled == length {
            break;
        }
        let element = elements.get_index(global, i)?;
        if let Some(view) = view_of(global, element) {
            let source = view.byte_slice();
            let take = source.len().min(length - filled);
            put(filled, &source[..take]);
            filled += take;
        }
    }
    Ok(filled)
}

pub(super) fn copy_bytes_from(global: &JSGlobalObject, args: Args) -> JsResult<JSValue> {
    let value = args.get(0);
    let Some(view) = view_of(global, value) else {
        return Err(errors::invalid_arg_type(
            global,
            "view",
            "TypedArray",
            value,
        ));
    };
    if view.len == 0 {
        return empty(global);
    }

    let offset_value = args.get(1);
    let length_value = args.get(2);
    let bytes = view.byte_slice();
    if offset_value.is_undefined() && length_value.is_undefined() {
        return copy_of(global, bytes);
    }

    let mut offset = 0.0;
    if !offset_value.is_undefined() {
        offset = validate_integer(global, offset_value, "offset", 0.0, MAX_SAFE_INTEGER)?;
        if offset >= view.len as f64 {
            return empty(global);
        }
    }
    let mut end = view.len as f64;
    if !length_value.is_undefined() {
        let length = validate_integer(global, length_value, "length", 0.0, MAX_SAFE_INTEGER)?;
        end = end.min(offset + length);
    }
    let element = view.bytes_per_element().map_or(1, usize::from);
    let start = (offset as usize * element).min(bytes.len());
    let end = (end as usize * element).clamp(start, bytes.len());
    copy_of(global, &bytes[start..end])
}

pub(super) fn is_encoding(global: &JSGlobalObject, args: Args) -> JsResult<JSValue> {
    let value = args.get(0);
    if !value.is_string_literal() {
        return Ok(JSValue::js_boolean(false));
    }
    let name = value.to_js_string_view(global)?;
    Ok(JSValue::js_boolean(encoding_named(&name).is_some()))
}

/// The bytes of `text` in `encoding`, in a new `Buffer`.
pub(super) fn from_text(
    global: &JSGlobalObject,
    text: &bun_core::String,
    encoding: Encoding,
) -> JsResult<JSValue> {
    let constructed = if text.is_8bit() {
        let bytes = text.latin1();
        match encoding {
            Encoding::Latin1 | Encoding::Ascii => return copy_of(global, bytes),
            Encoding::Utf8 if strings::first_non_ascii(bytes).is_none() => {
                return copy_of(global, bytes);
            }
            _ => encoding::construct_from_latin1(global, bytes, encoding as u8),
        }
    } else {
        let units = text.utf16();
        match encoding {
            Encoding::Ucs2 | Encoding::Utf16le => {
                return copy_of(global, bun_core::slice_as_bytes(units));
            }
            _ => encoding::construct_from_utf16(global, units, encoding as u8),
        }
    };
    if constructed.is_empty() {
        return Err(JsError::Thrown);
    }
    Ok(constructed)
}

fn from_string(global: &JSGlobalObject, value: JSValue, encoding: JSValue) -> JsResult<JSValue> {
    let text = value.to_js_string_view(global)?;
    let mut chosen = Encoding::Utf8;
    if encoding.is_string_literal() {
        let name = encoding.to_js_string_view(global)?;
        chosen = match encoding_named(&name) {
            Some(encoding) => encoding,
            None => return Err(errors::unknown_encoding(global, &name)),
        };
    }
    if text.is_empty() {
        return empty(global);
    }
    from_text(global, &text, chosen)
}

/// `Buffer.from(arrayBuffer, byteOffset, length)` shares the memory.
fn from_array_buffer(
    global: &JSGlobalObject,
    value: JSValue,
    offset_value: JSValue,
    length_value: JSValue,
) -> JsResult<JSValue> {
    let detached = JsLocal::new(JsHeap::from_global(global), value)
        .downcast::<JSArrayBuffer>()
        .is_some_and(|buffer| buffer.is_detached());
    if detached {
        return errors::type_error(global, format_args!("Buffer is detached"));
    }
    let Some(buffer) = value.as_array_buffer(global) else {
        return errors::type_error(global, format_args!("Buffer is detached"));
    };
    let byte_length = buffer.byte_len;
    let mut offset = 0;
    let mut length = byte_length;
    let mut offset_number = 0.0;

    if !offset_value.is_undefined() {
        offset_number = to_number(global, offset_value)?;
        if offset_number.is_nan() {
            offset_number = 0.0;
        }
        if offset_number > byte_length as f64 || offset_number.trunc() < 0.0 {
            return Err(errors::buffer_out_of_bounds(global, Some("offset")));
        }
        offset = offset_number as usize;
        length -= offset;
    }

    if !length_value.is_undefined() {
        let number = to_number(global, length_value)?;
        if number > 0.0 {
            if number > byte_length as f64 - offset_number {
                return Err(errors::buffer_out_of_bounds(global, Some("length")));
            }
            length = number as usize;
        } else {
            length = 0;
        }
    } else if buffer.resizable {
        length = usize::MAX;
    }

    engine::over_array_buffer(global, value, offset, length)
}

/// `new Buffer(..)` and `Buffer(..)`, which are the same.
pub(super) fn buffer(global: &JSGlobalObject, args: Args) -> JsResult<JSValue> {
    if args.count() == 0 {
        return empty(global);
    }
    let value = args.get(0);
    if value.is_any_int() {
        if args.get(1).is_string_literal() {
            return Err(errors::invalid_arg_type(global, "string", "string", value));
        }
        let size = value.as_number();
        if size < 0.0 || size > MAX_LENGTH {
            return Err(errors::outside(global, "size", 0.0, MAX_LENGTH, size));
        }
        return engine::zeroed(global, size as usize);
    }
    if value.is_number() {
        let length = size_argument(global, value)?;
        return engine::zeroed(global, length);
    }
    if value.is_undefined_or_null() || value.is_boolean() {
        let received = value.to_bun_string(global)?;
        return errors::type_error(
            global,
            format_args!(
                "The first argument must be of type string or an instance of Buffer, ArrayBuffer, Array or an Array-like object. Received {received}"
            ),
        );
    }
    if value.is_cell() {
        let kind = value.js_type();
        if kind == JSType::String
            || kind == JSType::StringObject
            || kind == JSType::DerivedStringObject
        {
            return from_string(global, value, args.get(1));
        }
        if kind == JSType::ArrayBuffer {
            return from_array_buffer(global, value, args.get(1), args.get(2));
        }
        if let Some(view) = view_of(global, value) {
            if is_detached(global, value) {
                return Err(global.throw_value(
                    global.create_range_error_instance(format_args!("Buffer is detached")),
                ));
            }
            let bytewise = view.typed_array_type == JSType::Uint8Array
                || view.typed_array_type == JSType::Uint8ClampedArray
                || view.typed_array_type == JSType::DataView;
            return if bytewise {
                copy_of(global, view.byte_slice())
            } else if view.len == 0 {
                empty(global)
            } else {
                engine::from_array_like(global, value)
            };
        }
    }
    engine::from_array_like(global, value)
}

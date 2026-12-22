//! `compare`, `copy`, `equals`, `indexOf`, `lastIndexOf`, `includes` and `swap*`.

use bun_jsc::{ArrayBuffer, JSGlobalObject, JSValue, JsResult};
use bun_node_buffer::{SearchRange, copy_offset, search_range, search_window, to_int32};

use crate::node::Encoding;

use super::construct::from_text;
use super::errors;
use super::{
    Args, MAX_LENGTH, encoding_named, is_detached, receiver, strict_this, to_number, uint8array_of,
    validate_integer, view_now, view_of,
};

fn number(value: i64) -> JSValue {
    JSValue::js_number(value as f64)
}

/// `buf.compare(target, targetStart, targetEnd, sourceStart, sourceEnd)`
pub(super) fn compare(global: &JSGlobalObject, this: JSValue, args: Args) -> JsResult<JSValue> {
    let (_, source) = receiver(global, this, "compare")?;
    let target_value = args.get(0);
    let Some(target) = uint8array_of(global, target_value) else {
        return Err(errors::invalid_arg_instance(
            global,
            "target",
            "Buffer or Uint8Array",
            target_value,
        ));
    };

    let offset = |index: usize, name: &str, default: usize| -> JsResult<usize> {
        let value = args.get(index);
        if value.is_undefined() {
            return Ok(default);
        }
        validate_integer(global, value, name, 0.0, MAX_LENGTH).map(|it| it as usize)
    };
    let source_end = offset(4, "sourceEnd", source.byte_len)?;
    let source_start = offset(3, "sourceStart", 0)?;
    let target_end = offset(2, "targetEnd", target.byte_len)?;
    let target_start = offset(1, "targetStart", 0)?;

    if target_end > target.byte_len {
        return Err(errors::outside(
            global,
            "targetEnd",
            0.0,
            target.byte_len as f64,
            target_end as f64,
        ));
    }
    if source_end > source.byte_len {
        return Err(errors::outside(
            global,
            "sourceEnd",
            0.0,
            source.byte_len as f64,
            source_end as f64,
        ));
    }

    if source_start >= source_end {
        return Ok(number(if target_start >= target_end { 0 } else { -1 }));
    }
    if target_start >= target_end {
        return Ok(number(1));
    }
    let a = &source.byte_slice()[source_start..source_end];
    let b = &target.byte_slice()[target_start..target_end];
    Ok(number(i64::from(a.cmp(b) as i8)))
}

/// `memmove` of `count` bytes from `source` at `from` to `target` at `to`. Two views can be of the
/// same memory, so no slices of them exist at the same time. Each view has `byte_len` bytes at
/// `ptr`, the ranges are inside them as asserted, and `copy` allows them to overlap.
fn move_between(source: &ArrayBuffer, from: usize, target: &ArrayBuffer, to: usize, count: usize) {
    assert!(from + count <= source.byte_len && to + count <= target.byte_len);
    unsafe { core::ptr::copy(source.ptr.add(from), target.ptr.add(to), count) };
}

/// `buf.copy(target, targetStart, sourceStart, sourceEnd)`
pub(super) fn copy(global: &JSGlobalObject, this: JSValue, args: Args) -> JsResult<JSValue> {
    let this = strict_this(this);
    if uint8array_of(global, this).is_none() {
        return Err(errors::invalid_arg_instance(
            global,
            "source",
            "Buffer or Uint8Array",
            this,
        ));
    }
    let target = args.get(0);
    if view_of(global, target).is_none() {
        return Err(errors::invalid_arg_instance(
            global,
            "target",
            "Buffer or Uint8Array",
            target,
        ));
    }

    let offset = |value: JSValue| -> JsResult<f64> {
        Ok(copy_offset(to_number(global, value)?, value.is_number()))
    };
    let negative = |name: &str, value: f64| {
        errors::out_of_range_number(global, name, format_args!(">= 0"), value)
    };

    let mut target_start = 0.0;
    if !args.get(1).is_undefined() {
        target_start = offset(args.get(1))?;
        if target_start < 0.0 {
            return Err(negative("targetStart", target_start));
        }
    }
    let mut source_start = 0.0;
    if !args.get(2).is_undefined() {
        source_start = offset(args.get(2))?;
        let length = view_now(global, this).byte_len;
        if source_start < 0.0 || source_start > length as f64 {
            return Err(errors::out_of_range_number(
                global,
                "sourceStart",
                format_args!(">= 0 && <= {length}"),
                source_start,
            ));
        }
    }
    let mut source_end = None;
    if !args.get(3).is_undefined() {
        let end = offset(args.get(3))?;
        if end < 0.0 {
            return Err(negative("sourceEnd", end));
        }
        source_end = Some(end);
    }

    let source = view_now(global, this);
    let target = view_now(global, target);
    let source_end = source_end
        .filter(|&end| end <= source.byte_len as f64)
        .unwrap_or(source.byte_len as f64);
    if target_start >= target.byte_len as f64 || source_start >= source_end {
        return Ok(number(0));
    }

    let target_start = target_start as usize;
    let source_start = source_start as usize;
    let count = (source_end as usize - source_start).min(target.byte_len - target_start);
    move_between(&source, source_start, &target, target_start, count);
    Ok(JSValue::js_number(count as f64))
}

/// `buf.equals(otherBuffer)`
pub(super) fn equals(global: &JSGlobalObject, this: JSValue, args: Args) -> JsResult<JSValue> {
    let (_, view) = receiver(global, this, "equals")?;
    if args.count() < 1 {
        return Err(errors::not_enough_arguments(global));
    }
    let other_value = args.get(0);
    let Some(other) = view_of(global, other_value) else {
        return Err(errors::invalid_arg_instance(
            global,
            "otherBuffer",
            "Buffer or Uint8Array",
            other_value,
        ));
    };
    Ok(JSValue::js_boolean(view.byte_slice() == other.byte_slice()))
}

/// Finds `needle` in `haystack`, which ends where the search does. UCS-2 searches whole units.
fn find(
    haystack: &[u8],
    needle: &[u8],
    offset: usize,
    forward: bool,
    utf16: bool,
) -> Option<usize> {
    let unit = if utf16 { 2 } else { 1 };
    let window = search_window(offset, haystack.len(), needle.len(), forward, unit)?;
    let haystack = &haystack[window.start * unit..window.end * unit];
    let found = if utf16 {
        let (haystack, needle) = (haystack.as_chunks::<2>().0, needle.as_chunks::<2>().0);
        if forward {
            bun_highway::memmem16_unaligned(haystack, needle)
        } else {
            bun_highway::memrmem16_unaligned(haystack, needle)
        }
    } else if !forward {
        bun_highway::memrmem(haystack, needle)
    } else if let [byte] = needle {
        bun_highway::index_of_char(haystack, *byte)
    } else {
        bun_highway::memmem(haystack, needle)
    };
    found.map(|position| (window.start + position) * unit)
}

struct Bounds {
    byte_offset: f64,
    end: f64,
    forward: bool,
}

fn search_bytes(
    haystack: &[u8],
    needle: &[u8],
    bounds: &Bounds,
    utf16: bool,
    length: usize,
) -> i64 {
    match search_range(
        length,
        bounds.byte_offset,
        bounds.end,
        needle.len(),
        bounds.forward,
        utf16,
    ) {
        SearchRange::Done(result) => result,
        SearchRange::Search { offset, end } => {
            find(&haystack[..end], needle, offset, bounds.forward, utf16)
                .map_or(-1, |found| found as i64)
        }
    }
}

fn search_number(haystack: &[u8], byte: u8, bounds: &Bounds) -> i64 {
    let found = match search_range(
        haystack.len(),
        bounds.byte_offset,
        bounds.end,
        1,
        bounds.forward,
        false,
    ) {
        SearchRange::Done(result) => return result,
        SearchRange::Search { offset, .. } if !bounds.forward => {
            bun_highway::last_index_of_char(&haystack[..=offset], byte)
        }
        SearchRange::Search { offset, end } => {
            bun_highway::index_of_char(&haystack[offset..end], byte).map(|found| found + offset)
        }
    };
    found.map_or(-1, |found| found as i64)
}

/// `bidirectionalIndexOf`: where `value` is in `this`, or -1.
fn position_of(
    global: &JSGlobalObject,
    this: JSValue,
    byte_length: usize,
    args: Args,
    forward: bool,
) -> JsResult<i64> {
    let value = args.get(0);
    let byte_offset_value = args.get(1);
    let mut end_value = args.get(2);
    let mut encoding_value = args.get(3);

    if end_value.is_string() {
        encoding_value = end_value;
        end_value = JSValue::UNDEFINED;
    }
    let mut end = f64::INFINITY;
    if !end_value.is_undefined() {
        end = to_number(global, end_value)?;
        if end.is_nan() {
            end = f64::INFINITY;
        }
    }

    let mut byte_offset = f64::NAN;
    if byte_offset_value.is_string() {
        encoding_value = byte_offset_value;
    } else {
        byte_offset = to_number(global, byte_offset_value)?;
        byte_offset = byte_offset.clamp(-2_147_483_648.0, 2_147_483_648.0);
    }
    if byte_offset.is_nan() {
        byte_offset = if forward { 0.0 } else { byte_length as f64 };
    }
    let bounds = Bounds {
        byte_offset,
        end,
        forward,
    };

    if value.is_number() {
        let byte = to_int32(value.as_number()) as u8;
        let view = view_now(global, this);
        if is_detached(global, this) {
            return Ok(-1);
        }
        return Ok(search_number(view.byte_slice(), byte, &bounds));
    }

    let mut chosen = Some(Encoding::Utf8);
    let mut encoding_name = None;
    if !encoding_value.is_undefined() {
        let name = encoding_value.to_js_string_view(global)?;
        chosen = encoding_named(&name);
        if chosen.is_none() {
            encoding_name = Some(bun_core::String::clone(&name));
        }
    }

    if value.is_string() {
        let Some(chosen) = chosen else {
            let name = encoding_name.unwrap_or_default();
            return Err(errors::unknown_encoding(global, &name));
        };
        let text = value.to_js_string_view(global)?;
        let view = view_now(global, this);
        if is_detached(global, this) {
            return Ok(-1);
        }
        let utf16 = matches!(chosen, Encoding::Ucs2 | Encoding::Utf16le);
        let length = if utf16 {
            view.byte_len & !1
        } else {
            view.byte_len
        };
        let in_place = if text.is_8bit() {
            let bytes = text.latin1();
            let as_is = matches!(chosen, Encoding::Latin1 | Encoding::Ascii)
                || (chosen == Encoding::Utf8
                    && bun_core::strings::first_non_ascii(bytes).is_none());
            as_is.then_some(bytes)
        } else {
            utf16.then(|| bun_core::slice_as_bytes(text.utf16()))
        };
        if let Some(needle) = in_place {
            return Ok(search_bytes(
                view.byte_slice(),
                needle,
                &bounds,
                utf16,
                length,
            ));
        }
        let encoded = from_text(global, &text, chosen)?;
        let needle = view_now(global, encoded);
        return Ok(search_bytes(
            view.byte_slice(),
            needle.byte_slice(),
            &bounds,
            utf16,
            length,
        ));
    }

    if uint8array_of(global, value).is_some() {
        let utf16 = matches!(chosen, Some(Encoding::Ucs2 | Encoding::Utf16le));
        let view = view_now(global, this);
        if is_detached(global, this) {
            return Ok(-1);
        }
        let needle = view_now(global, value);
        return Ok(search_bytes(
            view.byte_slice(),
            needle.byte_slice(),
            &bounds,
            utf16,
            view.byte_len,
        ));
    }

    let received = JSGlobalObject::determine_specific_type(global, value)?;
    Err(global
        .err(
            bun_jsc::ErrorCode::INVALID_ARG_TYPE,
            format_args!(
                "The \"value\" argument must be one of type number or string or an instance of Buffer or Uint8Array. Received {received}"
            ),
        )
        .throw())
}

fn run_index_of(
    global: &JSGlobalObject,
    this: JSValue,
    args: Args,
    method: &str,
    forward: bool,
) -> JsResult<i64> {
    let (this, view) = receiver(global, this, method)?;
    position_of(global, this, view.byte_len, args, forward)
}

pub(super) fn index_of(global: &JSGlobalObject, this: JSValue, args: Args) -> JsResult<JSValue> {
    run_index_of(global, this, args, "indexOf", true).map(number)
}

pub(super) fn last_index_of(
    global: &JSGlobalObject,
    this: JSValue,
    args: Args,
) -> JsResult<JSValue> {
    run_index_of(global, this, args, "lastIndexOf", false).map(number)
}

pub(super) fn includes(global: &JSGlobalObject, this: JSValue, args: Args) -> JsResult<JSValue> {
    run_index_of(global, this, args, "includes", true).map(|found| JSValue::js_boolean(found != -1))
}

/// `buf.swap16()`, `buf.swap32()` and `buf.swap64()`.
pub(super) fn swap<const WIDTH: usize>(
    global: &JSGlobalObject,
    this: JSValue,
    _: Args,
) -> JsResult<JSValue> {
    let method = match WIDTH {
        2 => "swap16",
        4 => "swap32",
        _ => "swap64",
    };
    let (this, mut view) = receiver(global, this, method)?;
    if view.byte_len % WIDTH != 0 {
        return Err(global
            .err(
                bun_jsc::ErrorCode::INVALID_BUFFER_SIZE,
                format_args!("Buffer size must be a multiple of {}-bits", WIDTH * 8),
            )
            .throw());
    }
    bun_highway::swap_bytes::<WIDTH>(view.byte_slice_mut());
    Ok(this)
}

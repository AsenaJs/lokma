//! `Bun.stringWidth`, `Bun.stripANSI`, `Bun.sliceAnsi`, `Bun.wrapAnsi` and `Bun.escapeHTML`, the
//! JavaScript side of `bun_text`, and the global `atob`.

use bun_base64::DecodeAllocError;
use bun_jsc::bindgen::{self, JsHeap, JsLocal, JsScope};
use bun_jsc::{DOMExceptionCode, JSString, JSValue, JsResult};
use bun_text::{OutOfMemory, Sliced, Unit, WrapOptions};

use crate::generated_bindgen::text_object::{
    SliceAnsiOptions, StringWidthOptions, WrapAnsiOptions,
};

/// The characters of a string of either width.
enum Characters<'s> {
    Latin1(&'s [u8]),
    Utf16(&'s [u16]),
}

impl<'s> Characters<'s> {
    fn of(string: &'s bun_core::String) -> Self {
        if string.is_utf16() {
            Characters::Utf16(string.utf16())
        } else {
            Characters::Latin1(string.latin1())
        }
    }
}

trait IntoJsString: Unit {
    fn into_js_string<'a>(
        heap: &JsHeap<'a>,
        units: Vec<Self>,
    ) -> bindgen::Result<'a, JsLocal<'a, JSString>>;
}

impl IntoJsString for u8 {
    fn into_js_string<'a>(
        heap: &JsHeap<'a>,
        units: Vec<u8>,
    ) -> bindgen::Result<'a, JsLocal<'a, JSString>> {
        heap.create_latin1_string_from_vec(units)
    }
}

impl IntoJsString for u16 {
    fn into_js_string<'a>(
        heap: &JsHeap<'a>,
        units: Vec<u16>,
    ) -> bindgen::Result<'a, JsLocal<'a, JSString>> {
        heap.create_utf16_string_from_vec(units)
    }
}

/// `input` itself for `None`, else a string of the units.
fn string_or_input<'a, T: IntoJsString>(
    heap: &JsHeap<'a>,
    input: JsLocal<'a, JSString>,
    result: Result<Option<Vec<T>>, OutOfMemory>,
) -> bindgen::Result<'a, JsLocal<'a, JSString>> {
    match result {
        Ok(None) => Ok(input),
        Ok(Some(units)) => T::into_js_string(heap, units),
        Err(OutOfMemory) => Err(heap.out_of_memory()),
    }
}

pub(crate) fn escape_html<'a>(
    heap: &JsHeap<'a>,
    input: JsLocal<'a, JSString>,
) -> bindgen::Result<'a, JsLocal<'a, JSString>> {
    let view = input.view(heap)?;
    let limit = bun_core::String::max_length();
    match Characters::of(&view) {
        Characters::Latin1(text) => {
            string_or_input(heap, input, bun_text::escape_html(text, limit))
        }
        Characters::Utf16(text) => string_or_input(heap, input, bun_text::escape_html(text, limit)),
    }
}

pub(crate) fn strip_ansi<'a>(
    heap: &JsHeap<'a>,
    input: JsLocal<'a, JSString>,
) -> bindgen::Result<'a, JsLocal<'a, JSString>> {
    let view = input.view(heap)?;
    let limit = bun_core::String::max_length();
    match Characters::of(&view) {
        Characters::Latin1(text) => string_or_input(heap, input, bun_text::strip_ansi(text, limit)),
        Characters::Utf16(text) => string_or_input(heap, input, bun_text::strip_ansi(text, limit)),
    }
}

/// https://infra.spec.whatwg.org/#forgiving-base64-decode, one character for each byte.
pub(crate) fn atob<'a>(
    heap: &JsHeap<'a>,
    input: Option<JsLocal<'a, JSString>>,
) -> bindgen::Result<'a, JsLocal<'a, JSString>> {
    let Some(input) = input else {
        return Err(heap.type_error(format_args!("atob requires 1 argument (a string)")));
    };
    let view = input.view(heap)?;
    let invalid = || heap.dom_exception(DOMExceptionCode::InvalidCharacterError, format_args!(""));
    let mut narrowed = Vec::new();
    let encoded = match Characters::of(&view) {
        Characters::Latin1(text) => text,
        Characters::Utf16(text) => {
            narrowed
                .try_reserve_exact(text.len())
                .map_err(|_| heap.out_of_memory())?;
            for &unit in text {
                narrowed.push(u8::try_from(unit).map_err(|_| invalid())?);
            }
            &narrowed
        }
    };
    let decoded = bun_base64::decode_forgiving_alloc(encoded).map_err(|error| match error {
        DecodeAllocError::DecodingFailed => invalid(),
        DecodeAllocError::OutOfMemory => heap.out_of_memory(),
    })?;
    heap.create_latin1_string_from_vec(decoded)
}

/// An option that is a boolean, and keeps its default for `undefined`, `null` and `""`.
fn flag(value: JsLocal<'_>, default: bool) -> bool {
    let value = value.to_js();
    if value.is_undefined_or_null() || (value.is_string_literal() && !value.to_boolean()) {
        return default;
    }
    value.to_boolean()
}

#[derive(Clone, Copy)]
struct WidthFlags {
    count_ansi: bool,
    ambiguous_is_narrow: bool,
    per_code_point: bool,
}

pub(crate) fn string_width<'a>(
    cx: &mut JsScope<'a>,
    input: Option<JsLocal<'a, JSString>>,
    options: JsLocal<'a>,
) -> bindgen::Result<'a, f64> {
    let Some(input) = input else {
        return Ok(0.0);
    };
    let view = input.view(&cx.heap)?;
    if view.length() == 0 {
        return Ok(0.0);
    }
    let mut flags = WidthFlags {
        count_ansi: false,
        ambiguous_is_narrow: true,
        per_code_point: false,
    };
    let options = options.to_js();
    if options.is_object() {
        flags = StringWidthOptions::from_js(cx.global(), options, |given| {
            Ok(WidthFlags {
                count_ansi: flag(given.count_ansi_escape_codes, flags.count_ansi),
                ambiguous_is_narrow: flag(given.ambiguous_is_narrow, flags.ambiguous_is_narrow),
                per_code_point: flag(given.per_code_point, flags.per_code_point),
            })
        })?;
    }
    let (count_ansi, ambiguous_as_wide) = (flags.count_ansi, !flags.ambiguous_is_narrow);
    let width = match Characters::of(&view) {
        Characters::Latin1(text) if flags.per_code_point => {
            bun_text::per_code_point_width(text, count_ansi, ambiguous_as_wide)
        }
        Characters::Utf16(text) if flags.per_code_point => {
            bun_text::per_code_point_width(text, count_ansi, ambiguous_as_wide)
        }
        Characters::Latin1(text) => bun_text::latin1_width(text, count_ansi, ambiguous_as_wide),
        Characters::Utf16(text) => bun_text::utf16_width(text, count_ansi, ambiguous_as_wide),
    };
    Ok(width as f64)
}

/// `ToIntegerOrInfinity`, or `default` for `undefined`.
fn integer_or(cx: &mut JsScope<'_>, value: JsLocal<'_>, default: f64) -> JsResult<f64> {
    let value = value.to_js();
    if value.is_undefined() {
        return Ok(default);
    }
    let number = value.to_number(cx.global())?;
    Ok(if number.is_nan() {
        0.0
    } else {
        number.trunc() + 0.0
    })
}

pub(crate) fn wrap_ansi<'a>(
    cx: &mut JsScope<'a>,
    input: JsLocal<'a, JSString>,
    columns: JsLocal<'a>,
    options: JsLocal<'a>,
) -> bindgen::Result<'a, JsLocal<'a, JSString>> {
    let view = input.view(&cx.heap)?;
    if view.length() == 0 {
        return Ok(input);
    }
    let columns = integer_or(cx, columns, 0.0)?;
    let columns = if columns > 0.0 && columns.is_finite() {
        columns as usize
    } else {
        0
    };
    let mut settings = WrapOptions {
        hard: false,
        word_wrap: true,
        trim: true,
        ambiguous_is_narrow: true,
    };
    let options = options.to_js();
    if options.is_object() {
        settings = WrapAnsiOptions::from_js(cx.global(), options, |given| {
            let ambiguous = given.ambiguous_is_narrow.to_js();
            Ok(WrapOptions {
                hard: given.hard.to_boolean(),
                word_wrap: given.word_wrap.to_js() != JSValue::FALSE,
                trim: given.trim.to_js() != JSValue::FALSE,
                ambiguous_is_narrow: ambiguous.is_undefined() || ambiguous.to_boolean(),
            })
        })?;
    }
    let limit = bun_core::String::max_length();
    let heap = &cx.heap;
    match Characters::of(&view) {
        Characters::Latin1(text) => string_or_input(
            heap,
            input,
            bun_text::wrap_ansi(text, columns, settings, limit),
        ),
        Characters::Utf16(text) => string_or_input(
            heap,
            input,
            bun_text::wrap_ansi(text, columns, settings, limit),
        ),
    }
}

/// The columns of a slice and the ambiguous width.
#[derive(Clone, Copy)]
struct Range {
    start: f64,
    end: f64,
    ambiguous_as_wide: bool,
}

fn slice_into_js<'a, I: Unit, O: IntoJsString>(
    heap: &JsHeap<'a>,
    input: JsLocal<'a, JSString>,
    text: &[I],
    ellipsis: &[O],
    ellipsis_width: usize,
    range: Range,
) -> bindgen::Result<'a, JsLocal<'a, JSString>> {
    let sliced = bun_text::slice_ansi(
        text,
        range.start,
        range.end,
        ellipsis,
        ellipsis_width,
        range.ambiguous_as_wide,
        bun_core::String::max_length(),
    );
    match sliced {
        Ok(Sliced::Unchanged) => Ok(input),
        Ok(Sliced::Ellipsis) => {
            let mut units = Vec::new();
            units
                .try_reserve_exact(ellipsis.len())
                .map_err(|_| heap.out_of_memory())?;
            units.extend_from_slice(ellipsis);
            O::into_js_string(heap, units)
        }
        Ok(Sliced::Text(units)) => O::into_js_string(heap, units),
        Err(OutOfMemory) => Err(heap.out_of_memory()),
    }
}

pub(crate) fn slice_ansi<'a>(
    cx: &mut JsScope<'a>,
    input: JsLocal<'a, JSString>,
    start: JsLocal<'a>,
    end: JsLocal<'a>,
    ellipsis_or_options: JsLocal<'a>,
    ambiguous_is_narrow: JsLocal<'a>,
) -> bindgen::Result<'a, JsLocal<'a, JSString>> {
    let view = input.view(&cx.heap)?;
    if view.length() == 0 {
        return Ok(input);
    }
    let start = integer_or(cx, start, 0.0)?;
    let end = integer_or(cx, end, f64::INFINITY)?;
    let mut range = Range {
        start,
        end,
        ambiguous_as_wide: false,
    };

    let fourth = ellipsis_or_options.to_js();
    let fifth = ambiguous_is_narrow.to_js();
    let mut ellipsis = None;
    if fourth.is_string_literal() {
        ellipsis = Some(fourth);
    }
    if fourth.is_boolean() {
        range.ambiguous_as_wide = !fourth.as_boolean();
    } else if (ellipsis.is_some() || fourth.is_undefined()) && fifth.is_boolean() {
        range.ambiguous_as_wide = !fifth.as_boolean();
    } else if fourth.is_object() {
        SliceAnsiOptions::from_js(cx.global(), fourth, |given| {
            let value = given.ellipsis.to_js();
            if value.is_string_literal() {
                ellipsis = Some(value);
            }
            let ambiguous = given.ambiguous_is_narrow.to_js();
            if !ambiguous.is_undefined() {
                range.ambiguous_as_wide = !ambiguous.to_boolean();
            }
            Ok(())
        })?;
    }
    let ellipsis_view = match ellipsis.and_then(|value| JsLocal::new(&cx.heap, value).as_string()) {
        Some(string) => Some(string.view(&cx.heap)?),
        None => None,
    };
    let ellipsis = match &ellipsis_view {
        Some(view) => Characters::of(view),
        None => Characters::Latin1(&[]),
    };

    let heap = &cx.heap;
    let wide = range.ambiguous_as_wide;
    match (Characters::of(&view), ellipsis) {
        (Characters::Latin1(text), Characters::Latin1(mark)) => {
            let width = bun_text::latin1_width(mark, false, wide);
            slice_into_js(heap, input, text, mark, width, range)
        }
        (Characters::Latin1(text), Characters::Utf16(mark)) => {
            let width = bun_text::utf16_width(mark, false, wide);
            slice_into_js(heap, input, text, mark, width, range)
        }
        (Characters::Utf16(text), Characters::Utf16(mark)) => {
            let width = bun_text::utf16_width(mark, false, wide);
            slice_into_js(heap, input, text, mark, width, range)
        }
        (Characters::Utf16(text), Characters::Latin1(mark)) => {
            let width = bun_text::latin1_width(mark, false, wide);
            let mut widened = Vec::new();
            widened
                .try_reserve_exact(mark.len())
                .map_err(|_| heap.out_of_memory())?;
            widened.extend(mark.iter().map(|&byte| u16::from(byte)));
            slice_into_js(heap, input, text, &widened, width, range)
        }
    }
}

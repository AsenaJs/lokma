//! `Buffer`. The engine glue makes the prototype and the constructor and hangs on them the functions
//! that `node_buffer.bind.ts` declares. It also makes the objects: see [`engine`].

mod construct;
mod errors;
mod fill;
mod numbers;
mod search;
mod text;

pub(crate) use errors::{invalid_arg_type, invalid_this, not_enough_arguments, unknown_encoding};

use bun_jsc::bindgen::{JsHeap, JsLocal, JsScope};
use bun_jsc::{ArrayBuffer, JSArrayBufferView, JSGlobalObject, JSType, JSValue, JsResult};

use crate::node::Encoding;

/// What the engine glue defines: `JSBuffer.cpp` on JavaScriptCore, `glue/node_buffer.c` on quickjs.
pub(crate) mod engine {
    use bun_jsc::{
        ArrayBuffer, JSGlobalObject, JSValue, JsResult, call_check_slow, call_zero_is_throw,
    };

    mod ffi {
        use bun_jsc::{JSGlobalObject, JSValue};

        unsafe extern "C" {
            pub(super) safe fn JSBuffer__bufferFromLength(
                global: &JSGlobalObject,
                length: i64,
            ) -> JSValue;
            pub(super) safe fn JSBuffer__bufferUninitialized(
                global: &JSGlobalObject,
                length: usize,
                bytes: &mut *mut u8,
            ) -> JSValue;
            pub(super) safe fn JSBuffer__bufferOfArrayBuffer(
                global: &JSGlobalObject,
                array_buffer: JSValue,
                byte_offset: usize,
                length: usize,
            ) -> JSValue;
            pub(super) safe fn JSBuffer__bufferOfView(
                global: &JSGlobalObject,
                view: JSValue,
                byte_offset: usize,
                length: usize,
            ) -> JSValue;
            pub(super) safe fn JSBuffer__bufferOfArrayLike(
                global: &JSGlobalObject,
                value: JSValue,
            ) -> JSValue;
            pub(super) safe fn JSBuffer__isArray(global: &JSGlobalObject, value: JSValue) -> bool;
            pub(super) safe fn JSBuffer__ownProperties(
                global: &JSGlobalObject,
                view: JSValue,
                include_dont_enum: bool,
            ) -> JSValue;
            pub(super) safe fn JSBuffer__property(
                global: &JSGlobalObject,
                view: JSValue,
                key: JSValue,
            ) -> JSValue;
            pub(super) safe fn JSBuffer__inspectMaxBytes(global: &JSGlobalObject) -> f64;
        }
    }

    pub(super) fn zeroed(global: &JSGlobalObject, length: usize) -> JsResult<JSValue> {
        call_zero_is_throw(global, || {
            ffi::JSBuffer__bufferFromLength(global, i64::try_from(length).unwrap_or(i64::MAX))
        })
    }

    /// A new `Buffer` whose bytes are whatever the allocator left there. The caller writes all of
    /// them, through [`Self::write`] and [`Self::zero_from`], before JavaScript can see `buffer`.
    ///
    /// Those two are sound because the engine gave the object `length` writable bytes at `bytes`,
    /// the object is new and stays alive on the caller's stack, and nothing else reaches it until
    /// the caller returns it.
    pub(super) struct Uninitialized {
        pub(super) buffer: JSValue,
        bytes: *mut u8,
        length: usize,
    }

    impl Uninitialized {
        pub(super) fn write(&mut self, at: usize, source: &[u8]) {
            assert!(at <= self.length && source.len() <= self.length - at);
            if !source.is_empty() {
                unsafe {
                    core::ptr::copy_nonoverlapping(
                        source.as_ptr(),
                        self.bytes.add(at),
                        source.len(),
                    )
                };
            }
        }

        pub(super) fn zero_from(&mut self, at: usize) {
            if at < self.length {
                unsafe { self.bytes.add(at).write_bytes(0, self.length - at) };
            }
        }
    }

    pub(super) fn uninitialized(global: &JSGlobalObject, length: usize) -> JsResult<Uninitialized> {
        let mut bytes = core::ptr::null_mut();
        let buffer = call_zero_is_throw(global, || {
            ffi::JSBuffer__bufferUninitialized(global, length, &mut bytes)
        })?;
        let length = if bytes.is_null() { 0 } else { length };
        Ok(Uninitialized {
            buffer,
            bytes,
            length,
        })
    }

    /// `memmove` of `count` bytes from `source` at `from` to `target` at `to`. Two views can be of
    /// the same memory, so no slice of either exists while this runs. Each view has `byte_len` bytes
    /// at `ptr`, the ranges are inside them as asserted, and `copy` allows them to overlap.
    pub(super) fn copy_between(
        source: &ArrayBuffer,
        from: usize,
        target: &ArrayBuffer,
        to: usize,
        count: usize,
    ) {
        assert!(from <= source.byte_len && count <= source.byte_len - from);
        assert!(to <= target.byte_len && count <= target.byte_len - to);
        if count != 0 {
            unsafe { core::ptr::copy(source.ptr.add(from), target.ptr.add(to), count) };
        }
    }

    /// `length` of `usize::MAX` makes a `Buffer` that follows the length of a resizable buffer.
    pub(super) fn over_array_buffer(
        global: &JSGlobalObject,
        array_buffer: JSValue,
        byte_offset: usize,
        length: usize,
    ) -> JsResult<JSValue> {
        call_zero_is_throw(global, || {
            ffi::JSBuffer__bufferOfArrayBuffer(global, array_buffer, byte_offset, length)
        })
    }

    /// A `Buffer` over the `ArrayBuffer` of `view`.
    pub(super) fn over_view(
        global: &JSGlobalObject,
        view: JSValue,
        byte_offset: usize,
        length: usize,
    ) -> JsResult<JSValue> {
        call_zero_is_throw(global, || {
            ffi::JSBuffer__bufferOfView(global, view, byte_offset, length)
        })
    }

    /// The bytes `new Uint8Array(value)` would make, in a `Buffer`.
    pub(super) fn from_array_like(global: &JSGlobalObject, value: JSValue) -> JsResult<JSValue> {
        call_zero_is_throw(global, || ffi::JSBuffer__bufferOfArrayLike(global, value))
    }

    /// `Array.isArray`, which looks through proxies.
    pub(super) fn is_array(global: &JSGlobalObject, value: JSValue) -> JsResult<bool> {
        call_check_slow(global, || ffi::JSBuffer__isArray(global, value))
    }

    /// The own properties of `view` that are no indices, as `[name, key, name, key, ..]`. The name
    /// of a symbol is its description.
    pub(super) fn own_properties(
        global: &JSGlobalObject,
        view: JSValue,
        include_dont_enum: bool,
    ) -> JsResult<JSValue> {
        call_zero_is_throw(global, || {
            ffi::JSBuffer__ownProperties(global, view, include_dont_enum)
        })
    }

    /// `view[key]`
    pub(super) fn property(
        global: &JSGlobalObject,
        view: JSValue,
        key: JSValue,
    ) -> JsResult<JSValue> {
        call_zero_is_throw(global, || ffi::JSBuffer__property(global, view, key))
    }

    pub(super) fn inspect_max_bytes(global: &JSGlobalObject) -> f64 {
        ffi::JSBuffer__inspectMaxBytes(global)
    }
}

/// `Buffer::kMaxLength`, what `validateNumber` allows as a size.
const MAX_LENGTH: f64 = 4_294_967_296.0;
const MAX_SAFE_INTEGER: f64 = 9_007_199_254_740_991.0;

#[derive(Clone, Copy)]
struct Args<'a>(&'a [JSValue]);

impl Args<'_> {
    fn get(self, index: usize) -> JSValue {
        self.0.get(index).copied().unwrap_or(JSValue::UNDEFINED)
    }

    fn count(self) -> usize {
        self.0.len()
    }
}

/// A typed array or a `DataView`, as it is now.
pub(crate) fn view_of(global: &JSGlobalObject, value: JSValue) -> Option<ArrayBuffer> {
    value
        .as_array_buffer(global)
        .filter(|view| view.typed_array_type != JSType::ArrayBuffer)
}

fn uint8array_of(global: &JSGlobalObject, value: JSValue) -> Option<ArrayBuffer> {
    view_of(global, value).filter(|view| view.typed_array_type == JSType::Uint8Array)
}

/// The view `value` still is after JavaScript ran. A detached one has no bytes.
fn view_now(global: &JSGlobalObject, value: JSValue) -> ArrayBuffer {
    view_of(global, value).unwrap_or_default()
}

pub(crate) fn is_detached(global: &JSGlobalObject, value: JSValue) -> bool {
    JsLocal::new(JsHeap::from_global(global), value)
        .downcast::<JSArrayBufferView>()
        .is_some_and(|view| view.is_detached())
}

/// `this` as a function in strict mode sees it: the scope a bare call was made from is `undefined`.
fn strict_this(this: JSValue) -> JSValue {
    if this.is_cell() {
        let kind = this.js_type();
        if kind == JSType::GlobalLexicalEnvironment
            || kind == JSType::LexicalEnvironment
            || kind == JSType::ModuleEnvironment
            || kind == JSType::StrictEvalActivation
        {
            return JSValue::UNDEFINED;
        }
    }
    this
}

/// The receiver of the methods of `Buffer.prototype` that check it: a `Uint8Array`.
fn receiver(
    global: &JSGlobalObject,
    this: JSValue,
    method: &str,
) -> JsResult<(JSValue, ArrayBuffer)> {
    let this = strict_this(this);
    if this.is_undefined_or_null() {
        return errors::type_error(
            global,
            format_args!("Cannot convert undefined or null to object"),
        );
    }
    match uint8array_of(global, this) {
        Some(view) => Ok((this, view)),
        None => Err(errors::invalid_this(global, "Buffer", method)),
    }
}

fn to_number(global: &JSGlobalObject, value: JSValue) -> JsResult<f64> {
    match value.get_number() {
        Some(number) => Ok(number),
        None => value.to_number(global),
    }
}

/// ECMAScript `ToLength`.
fn to_length(global: &JSGlobalObject, value: JSValue) -> JsResult<usize> {
    let number = to_number(global, value)?;
    Ok(number.max(0.0).min(MAX_SAFE_INTEGER) as usize)
}

fn validate_number(
    global: &JSGlobalObject,
    value: JSValue,
    name: &str,
    min: f64,
    max: f64,
) -> JsResult<f64> {
    let Some(number) = value.get_number() else {
        return Err(errors::invalid_arg_type(global, name, "number", value));
    };
    if number < min || number > max || number.is_nan() {
        return Err(errors::not_between(global, name, min, max, number));
    }
    Ok(number)
}

fn validate_integer(
    global: &JSGlobalObject,
    value: JSValue,
    name: &str,
    min: f64,
    max: f64,
) -> JsResult<f64> {
    let Some(number) = value.get_number() else {
        return Err(errors::invalid_arg_type(global, name, "number", value));
    };
    if number % 1.0 != 0.0 {
        return Err(errors::out_of_range_number(
            global,
            name,
            format_args!("an integer"),
            number,
        ));
    }
    if number < min || number > max {
        return Err(errors::not_between(global, name, min, max, number));
    }
    Ok(number)
}

/// `BufferEncodingType` as the engine glue keeps it.
#[inline]
pub(crate) fn encoding_from_byte(byte: u8) -> Encoding {
    match byte {
        x if x == Encoding::Ucs2 as u8 => Encoding::Ucs2,
        x if x == Encoding::Utf16le as u8 => Encoding::Utf16le,
        x if x == Encoding::Latin1 as u8 => Encoding::Latin1,
        x if x == Encoding::Ascii as u8 => Encoding::Ascii,
        x if x == Encoding::Base64 as u8 => Encoding::Base64,
        x if x == Encoding::Base64url as u8 => Encoding::Base64url,
        x if x == Encoding::Hex as u8 => Encoding::Hex,
        x if x == Encoding::Buffer as u8 => Encoding::Buffer,
        _ => Encoding::Utf8,
    }
}

/// The names `BufferEncodingType` is parsed from. `Encoding` also knows `buffer` and `utf16-le`.
pub(crate) fn encoding_named(name: &bun_core::String) -> Option<Encoding> {
    let length = name.length();
    if !(3..=9).contains(&length) {
        return None;
    }
    let mut buffer = [0u8; 9];
    let bytes = if name.is_8bit() {
        name.latin1()
    } else {
        for (to, &unit) in buffer.iter_mut().zip(name.utf16()) {
            *to = u8::try_from(unit).ok()?;
        }
        &buffer[..length]
    };
    if bytes.eq_ignore_ascii_case(b"hex\0") {
        return Some(Encoding::Hex);
    }
    if bytes.eq_ignore_ascii_case(b"utf16-le") {
        return None;
    }
    Encoding::from(bytes).filter(|&encoding| encoding != Encoding::Buffer)
}

/// The encoding `name` names. `original` is what the caller passed, and only says which error an
/// unknown one is: with `validate`, a value that is no string is `ERR_INVALID_ARG_TYPE`.
fn parse_encoding_name(
    global: &JSGlobalObject,
    name: &bun_core::String,
    original: JSValue,
    validate: bool,
) -> JsResult<Encoding> {
    if let Some(encoding) = encoding_named(name) {
        return Ok(encoding);
    }
    if validate && !original.is_string_literal() {
        return Err(errors::invalid_arg_type(
            global, "encoding", "string", original,
        ));
    }
    Err(errors::unknown_encoding(global, name))
}

fn parse_encoding(global: &JSGlobalObject, value: JSValue, validate: bool) -> JsResult<Encoding> {
    let name = value.to_js_string_view(global)?;
    parse_encoding_name(global, &name, value, validate)
}

/// `undefined`, `null` and `""` are no encoding to `fill` and `alloc`, which take `utf8` then.
fn optional_encoding(global: &JSGlobalObject, value: JSValue) -> JsResult<Encoding> {
    if value.is_undefined_or_null() {
        return Ok(Encoding::Utf8);
    }
    let name = value.to_js_string_view(global)?;
    if value.is_string_literal() && name.is_empty() {
        return Ok(Encoding::Utf8);
    }
    parse_encoding_name(global, &name, value, true)
}

macro_rules! functions {
    ($($name:ident => $body:expr,)*) => {$(
        pub(crate) fn $name<'a>(
            cx: &mut JsScope<'a>,
            args: &'a [JsLocal<'a>],
        ) -> JsResult<JSValue> {
            $body(cx.global(), Args(JsLocal::to_js_slice(args)))
        }
    )*};
}

macro_rules! methods {
    ($($name:ident => $body:expr,)*) => {$(
        pub(crate) fn $name<'a>(
            cx: &mut JsScope<'a>,
            this_value: JsLocal<'a>,
            args: &'a [JsLocal<'a>],
        ) -> JsResult<JSValue> {
            $body(cx.global(), this_value.to_js(), Args(JsLocal::to_js_slice(args)))
        }
    )*};
}

functions! {
    alloc => construct::alloc,
    alloc_unsafe => construct::alloc_unsafe,
    alloc_unsafe_slow => construct::alloc_unsafe,
    slow_buffer => construct::alloc_unsafe,
    byte_length => construct::byte_length,
    compare_buffers => construct::compare,
    concat => construct::concat,
    copy_bytes_from => construct::copy_bytes_from,
    is_encoding => construct::is_encoding,
    construct => construct::buffer,
    construct_as_function => construct::buffer,
}

methods! {
    ascii_slice => text::slice_of::<{ Encoding::Ascii as u8 }>,
    base64_slice => text::slice_of::<{ Encoding::Base64 as u8 }>,
    base64url_slice => text::slice_of::<{ Encoding::Base64url as u8 }>,
    hex_slice => text::slice_of::<{ Encoding::Hex as u8 }>,
    latin1_slice => text::slice_of::<{ Encoding::Latin1 as u8 }>,
    utf16le_slice => text::slice_of::<{ Encoding::Utf16le as u8 }>,
    utf8_slice => text::slice_of::<{ Encoding::Utf8 as u8 }>,
    ascii_write => text::strict_write::<{ Encoding::Ascii as u8 }>,
    latin1_write => text::strict_write::<{ Encoding::Latin1 as u8 }>,
    utf8_write => text::strict_write::<{ Encoding::Utf8 as u8 }>,
    base64_write => text::clamping_write::<{ Encoding::Base64 as u8 }>,
    base64url_write => text::clamping_write::<{ Encoding::Base64url as u8 }>,
    hex_write => text::clamping_write::<{ Encoding::Hex as u8 }>,
    utf16le_write => text::clamping_write::<{ Encoding::Utf16le as u8 }>,
    write => text::write,
    stringify => text::to_string,
    subarray => text::slice,
    inspect => text::inspect,
    compare => search::compare,
    copy => search::copy,
    equals => search::equals,
    includes => search::includes,
    index_of => search::index_of,
    last_index_of => search::last_index_of,
    fill => fill::fill,
    swap16 => search::swap::<2>,
    swap32 => search::swap::<4>,
    swap64 => search::swap::<8>,
    read_int8 => numbers::read::<i8, true>,
    read_uint8 => numbers::read::<u8, true>,
    read_int16_le => numbers::read::<i16, true>,
    read_int16_be => numbers::read::<i16, false>,
    read_uint16_le => numbers::read::<u16, true>,
    read_uint16_be => numbers::read::<u16, false>,
    read_int32_le => numbers::read::<i32, true>,
    read_int32_be => numbers::read::<i32, false>,
    read_uint32_le => numbers::read::<u32, true>,
    read_uint32_be => numbers::read::<u32, false>,
    read_float_le => numbers::read::<f32, true>,
    read_float_be => numbers::read::<f32, false>,
    read_double_le => numbers::read::<f64, true>,
    read_double_be => numbers::read::<f64, false>,
    read_big_int64_le => numbers::read::<i64, true>,
    read_big_int64_be => numbers::read::<i64, false>,
    read_big_uint64_le => numbers::read::<u64, true>,
    read_big_uint64_be => numbers::read::<u64, false>,
    write_int8 => numbers::write::<i8, true>,
    write_uint8 => numbers::write::<u8, true>,
    write_int16_le => numbers::write::<i16, true>,
    write_int16_be => numbers::write::<i16, false>,
    write_uint16_le => numbers::write::<u16, true>,
    write_uint16_be => numbers::write::<u16, false>,
    write_int32_le => numbers::write::<i32, true>,
    write_int32_be => numbers::write::<i32, false>,
    write_uint32_le => numbers::write::<u32, true>,
    write_uint32_be => numbers::write::<u32, false>,
    write_float_le => numbers::write::<f32, true>,
    write_float_be => numbers::write::<f32, false>,
    write_double_le => numbers::write::<f64, true>,
    write_double_be => numbers::write::<f64, false>,
    write_big_int64_le => numbers::write_bigint::<true, true>,
    write_big_int64_be => numbers::write_bigint::<true, false>,
    write_big_uint64_le => numbers::write_bigint::<false, true>,
    write_big_uint64_be => numbers::write_bigint::<false, false>,
    read_int_le => numbers::read_var::<true, true>,
    read_int_be => numbers::read_var::<true, false>,
    read_uint_le => numbers::read_var::<false, true>,
    read_uint_be => numbers::read_var::<false, false>,
    write_int_le => numbers::write_var::<true, true>,
    write_int_be => numbers::write_var::<true, false>,
    write_uint_le => numbers::write_var::<false, true>,
    write_uint_be => numbers::write_var::<false, false>,
}

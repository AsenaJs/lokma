//! `buf.read*` and `buf.write*` of integers and floats, after `lib/internal/buffer.js`.

use bun_jsc::{ArrayBuffer, JSGlobalObject, JSType, JSValue, JsResult};
use bun_node_buffer::{int_range, is_in_int_range, read_int, write_int};

use super::errors;
use super::{Args, strict_this, to_number, view_of};

/// A number as it lies in a buffer.
pub(super) trait Scalar: Copy {
    const SIZE: usize;
    const IS_FLOAT: bool;
    /// The bounds of an integer.
    const RANGE: (f64, f64);

    fn load(bytes: &[u8], little_endian: bool) -> Self;
    fn store(number: f64, bytes: &mut [u8], little_endian: bool);
    fn to_js(self, global: &JSGlobalObject) -> JsResult<JSValue>;
}

/// The bytes of one scalar, in the order of this machine, which is little endian.
fn ordered<const N: usize>(bytes: &[u8], little_endian: bool) -> [u8; N] {
    let mut out = [0; N];
    out.copy_from_slice(&bytes[..N]);
    if !little_endian {
        out.reverse();
    }
    out
}

macro_rules! scalar {
    ($($t:ty: $float:expr, $range:expr, |$number:ident| $from:expr, |$value:ident, $global:ident| $to:expr;)*) => {$(
        impl Scalar for $t {
            const SIZE: usize = size_of::<$t>();
            const IS_FLOAT: bool = $float;
            const RANGE: (f64, f64) = $range;

            #[inline]
            fn load(bytes: &[u8], little_endian: bool) -> Self {
                <$t>::from_le_bytes(ordered(bytes, little_endian))
            }

            #[inline]
            fn store($number: f64, bytes: &mut [u8], little_endian: bool) {
                let value: $t = $from;
                bytes[..Self::SIZE].copy_from_slice(&value.to_le_bytes());
                if !little_endian {
                    bytes[..Self::SIZE].reverse();
                }
            }

            #[inline]
            fn to_js(self, $global: &JSGlobalObject) -> JsResult<JSValue> {
                let $value = self;
                $to
            }
        }
    )*};
}

/// The bytes may be any NaN, and a JavaScript number must be the canonical one.
fn number(value: f64) -> JSValue {
    JSValue::js_number(if value.is_nan() { f64::NAN } else { value })
}

scalar! {
    i8: false, (-128.0, 127.0), |n| bun_node_buffer::to_int32(n) as i8, |v, _g| Ok(number(f64::from(v)));
    u8: false, (0.0, 255.0), |n| bun_node_buffer::to_uint32(n) as u8, |v, _g| Ok(number(f64::from(v)));
    i16: false, (-32768.0, 32767.0), |n| bun_node_buffer::to_int32(n) as i16, |v, _g| Ok(number(f64::from(v)));
    u16: false, (0.0, 65535.0), |n| bun_node_buffer::to_uint32(n) as u16, |v, _g| Ok(number(f64::from(v)));
    i32: false, (-2_147_483_648.0, 2_147_483_647.0), |n| bun_node_buffer::to_int32(n), |v, _g| Ok(number(f64::from(v)));
    u32: false, (0.0, 4_294_967_295.0), |n| bun_node_buffer::to_uint32(n), |v, _g| Ok(number(f64::from(v)));
    f32: true, (0.0, 0.0), |n| n as f32, |v, _g| Ok(number(f64::from(v)));
    f64: true, (0.0, 0.0), |n| n, |v, _g| Ok(number(v));
    i64: false, (0.0, 0.0), |n| n as i64, |v, g| JSValue::from_int64_no_truncate(g, v);
    u64: false, (0.0, 0.0), |n| n as u64, |v, g| JSValue::from_uint64_no_truncate(g, v);
}

/// `this.length`: how many elements a typed array has. A `DataView` has none.
fn length_of(view: &ArrayBuffer) -> Option<usize> {
    (view.typed_array_type != JSType::DataView).then_some(view.len)
}

/// `validateNumber(offset, 'offset')`
fn check_offset_type(global: &JSGlobalObject, offset: JSValue) -> JsResult<f64> {
    match offset.get_number() {
        Some(number) => Ok(number),
        None => Err(errors::invalid_arg_type(global, "offset", "number", offset)),
    }
}

fn receiver(global: &JSGlobalObject, this: JSValue) -> JsResult<ArrayBuffer> {
    match view_of(global, this) {
        Some(view) => Ok(view),
        None => Err(errors::invalid_arg_type(
            global,
            "buf",
            "Buffer",
            strict_this(this),
        )),
    }
}

/// `boundsError(offset, buf.length - size)`
fn check_bounds(
    global: &JSGlobalObject,
    offset: f64,
    view: &ArrayBuffer,
    size: usize,
) -> JsResult<usize> {
    if offset.floor() != offset {
        return Err(errors::out_of_range_number(
            global,
            "offset",
            format_args!("an integer"),
            offset,
        ));
    }
    let Some(length) = length_of(view) else {
        return Err(errors::out_of_range_number(
            global,
            "offset",
            format_args!(">= 0 and <= NaN"),
            offset,
        ));
    };
    if length < size {
        return Err(errors::buffer_out_of_bounds(global, None));
    }
    let max = length - size;
    if !(offset >= 0.0 && offset <= max as f64) {
        return Err(errors::out_of_range_number(
            global,
            "offset",
            format_args!(">= 0 and <= {max}"),
            offset,
        ));
    }
    Ok(offset as usize)
}

/// The offset of an int32 or missing argument that is inside a typed array, with no other check.
#[inline]
fn quick_offset(offset: JSValue, view: &ArrayBuffer, size: usize) -> Option<usize> {
    let offset = if offset.is_undefined() {
        0
    } else {
        usize::try_from(offset.get_int32()?).ok()?
    };
    (offset + size <= length_of(view)?).then_some(offset)
}

/// `buf.readInt32LE(offset = 0)` and its kind.
pub(super) fn read<T: Scalar, const LITTLE: bool>(
    global: &JSGlobalObject,
    this: JSValue,
    args: Args,
) -> JsResult<JSValue> {
    let offset_value = args.get(0);
    let view = view_of(global, this);
    let quick = view
        .as_ref()
        .and_then(|view| quick_offset(offset_value, view, T::SIZE));
    let (view, offset) = match (view, quick) {
        (Some(view), Some(offset)) => (view, offset),
        (view, _) => {
            let offset = if offset_value.is_undefined() {
                0.0
            } else {
                check_offset_type(global, offset_value)?
            };
            let view = match view {
                Some(view) => view,
                None => receiver(global, this)?,
            };
            let offset = check_bounds(global, offset, &view, T::SIZE)?;
            (view, offset)
        }
    };
    T::load(&view.byte_slice()[offset..offset + T::SIZE], LITTLE).to_js(global)
}

/// `buf.writeInt32LE(value, offset = 0)` and its kind.
pub(super) fn write<T: Scalar, const LITTLE: bool>(
    global: &JSGlobalObject,
    this: JSValue,
    args: Args,
) -> JsResult<JSValue> {
    let offset_value = args.get(1);
    let value = to_number(global, args.get(0))?;
    let (min, max) = T::RANGE;
    let in_range = T::IS_FLOAT || !(value < min || value > max);
    let view = view_of(global, this);
    let quick = view
        .as_ref()
        .filter(|_| in_range)
        .and_then(|view| quick_offset(offset_value, view, T::SIZE));
    let (mut view, offset) = match (view, quick) {
        (Some(view), Some(offset)) => (view, offset),
        (view, _) => {
            let check_value = || -> JsResult<()> {
                if in_range {
                    return Ok(());
                }
                Err(errors::outside(global, "value", min, max, value))
            };
            let check_type = || -> JsResult<f64> {
                if offset_value.is_undefined() {
                    return Ok(0.0);
                }
                check_offset_type(global, offset_value)
            };
            let offset = if T::SIZE == 1 {
                let offset = check_type()?;
                check_value()?;
                offset
            } else {
                check_value()?;
                check_type()?
            };
            let view = match view {
                Some(view) => view,
                None => receiver(global, this)?,
            };
            let offset = check_bounds(global, offset, &view, T::SIZE)?;
            (view, offset)
        }
    };
    T::store(
        value,
        &mut view.byte_slice_mut()[offset..offset + T::SIZE],
        LITTLE,
    );
    Ok(JSValue::js_number((offset + T::SIZE) as f64))
}

/// `buf.writeBigInt64LE(value, offset = 0)` and its kind.
pub(super) fn write_bigint<const SIGNED: bool, const LITTLE: bool>(
    global: &JSGlobalObject,
    this: JSValue,
    args: Args,
) -> JsResult<JSValue> {
    let value = args.get(0);
    let offset_value = args.get(1);
    if !value.is_big_int() {
        return Err(errors::invalid_arg_type(global, "value", "bigint", value));
    }
    let (fits, range) = if SIGNED {
        (
            value.is_big_int_in_int64_range(i64::MIN, i64::MAX),
            ">= -(2n ** 63n) and < 2n ** 63n",
        )
    } else {
        (
            value.is_big_int_in_uint64_range(0, u64::MAX),
            ">= 0n and < 2n ** 64n",
        )
    };
    if !fits {
        return Err(errors::out_of_range_bigint(
            global,
            "value",
            format_args!("{range}"),
            value,
        ));
    }
    let bits = value.to_uint64_no_truncate();

    let Some(mut view) = view_of(global, this) else {
        if !offset_value.is_undefined() {
            check_offset_type(global, offset_value)?;
        }
        return receiver(global, this).map(|_| JSValue::UNDEFINED);
    };
    let mut offset = 0.0;
    if !offset_value.is_undefined() {
        offset = check_offset_type(global, offset_value)?;
        if offset.floor() != offset {
            return Err(errors::out_of_range_number(
                global,
                "offset",
                format_args!("an integer"),
                offset,
            ));
        }
    }
    let Some(length) = length_of(&view) else {
        return Err(errors::out_of_range_number(
            global,
            "offset",
            format_args!(">= 0 and <= NaN"),
            offset,
        ));
    };
    if length < 8 {
        return Err(errors::buffer_out_of_bounds(global, None));
    }
    let max = (length - 8) as f64;
    if offset < 0.0 || offset > max {
        return Err(errors::outside(global, "offset", 0.0, max, offset));
    }
    let offset = offset as usize;
    let bytes = if LITTLE {
        bits.to_le_bytes()
    } else {
        bits.to_be_bytes()
    };
    view.byte_slice_mut()[offset..offset + 8].copy_from_slice(&bytes);
    Ok(JSValue::js_number((offset + 8) as f64))
}

/// The `byteLength` argument of the variable width methods: 1 to 6.
fn check_byte_length(global: &JSGlobalObject, value: JSValue) -> JsResult<usize> {
    let Some(number) = value.get_number() else {
        return Err(errors::invalid_arg_type(
            global,
            "byteLength",
            "number",
            value,
        ));
    };
    if number >= 1.0 && number <= 6.0 && number.floor() == number {
        return Ok(number as usize);
    }
    let range = if number.floor() != number {
        "an integer"
    } else {
        ">= 1 and <= 6"
    };
    Err(errors::out_of_range_number(
        global,
        "byteLength",
        format_args!("{range}"),
        number,
    ))
}

/// `buf.readIntLE(offset, byteLength)` and its kind.
pub(super) fn read_var<const SIGNED: bool, const LITTLE: bool>(
    global: &JSGlobalObject,
    this: JSValue,
    args: Args,
) -> JsResult<JSValue> {
    let offset_value = args.get(0);
    if offset_value.is_undefined() {
        return Err(errors::invalid_arg_type(
            global,
            "offset",
            "number",
            offset_value,
        ));
    }
    let width = check_byte_length(global, args.get(1))?;
    let offset = check_offset_type(global, offset_value)?;
    let view = receiver(global, this)?;
    let offset = check_bounds(global, offset, &view, width)?;
    Ok(JSValue::js_number(read_int(
        &view.byte_slice()[offset..offset + width],
        LITTLE,
        SIGNED,
    )))
}

/// `checkInt()` for a value of `width` bytes, with its two ways to print the range.
fn check_var_value(
    global: &JSGlobalObject,
    value: f64,
    width: usize,
    signed: bool,
) -> JsResult<()> {
    if is_in_int_range(value, width, signed) {
        return Ok(());
    }
    if width <= 4 {
        let (min, max) = int_range(width, signed);
        return Err(errors::outside(global, "value", min, max, value));
    }
    let bits = 8 * width;
    Err(if signed {
        errors::out_of_range_number(
            global,
            "value",
            format_args!(">= -(2 ** {0}) and < 2 ** {0}", bits - 1),
            value,
        )
    } else {
        errors::out_of_range_number(
            global,
            "value",
            format_args!(">= 0 and < 2 ** {bits}"),
            value,
        )
    })
}

/// `buf.writeIntLE(value, offset, byteLength)` and its kind.
pub(super) fn write_var<const SIGNED: bool, const LITTLE: bool>(
    global: &JSGlobalObject,
    this: JSValue,
    args: Args,
) -> JsResult<JSValue> {
    let offset_value = args.get(1);
    let width = check_byte_length(global, args.get(2))?;
    let value = to_number(global, args.get(0))?;
    let offset = if width == 1 {
        let offset = check_offset_type(global, offset_value)?;
        check_var_value(global, value, width, SIGNED)?;
        offset
    } else {
        check_var_value(global, value, width, SIGNED)?;
        check_offset_type(global, offset_value)?
    };
    let mut view = receiver(global, this)?;
    let offset = check_bounds(global, offset, &view, width)?;
    write_int(
        &mut view.byte_slice_mut()[offset..offset + width],
        value,
        LITTLE,
    );
    Ok(JSValue::js_number((offset + width) as f64))
}

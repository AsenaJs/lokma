use core::ffi::c_void;

use bun_jsc::bindgen::{self, JsHeap, JsLocal, JsScope};
use bun_jsc::bun_string_jsc;
use bun_jsc::{self as jsc, ArrayBuffer, JSFunction, JSGlobalObject, JSObject, JSValue, JsResult};

use crate::generated_bindgen::{ffi, ffi_object};
use crate::removed_feature::throw_for_removed_feature;
use bun_removable_features::{Feature, is_removed};

/// Reinterpret a user-supplied raw address (from `bun:ffi` JS land) as a
/// JSC typed-array bytes deallocator. Centralized so the `usize → fn ptr`
/// reinterpretation lives in one place.
#[inline(always)]
fn deallocator_from_addr(addr: usize) -> jsc::JSTypedArrayBytesDeallocator {
    // SAFETY: `JSTypedArrayBytesDeallocator` is
    // `Option<unsafe extern "C" fn(*mut c_void, *mut c_void)>`, which under
    // the null-pointer optimisation is layout-compatible with a single
    // pointer-sized word — exactly `usize` here. `0` round-trips to `None`.
    // Any other word is a valid `unsafe fn` pointer.
    unsafe { core::mem::transmute::<usize, jsc::JSTypedArrayBytesDeallocator>(addr) }
}

unsafe extern "C" {
    safe fn FFI__ptr__put(global: &JSGlobalObject, object: &JSObject);
}

fn new_cstring(
    global_this: &JSGlobalObject,
    value: JSValue,
    byte_offset: Option<JSValue>,
    length_value: Option<JSValue>,
) -> JsResult<JSValue> {
    if is_removed(Feature::Ffi) {
        return Err(throw_for_removed_feature(global_this, Feature::Ffi));
    }
    let (ptr, len) = get_ptr_slice(global_this, value, byte_offset, length_value)?;
    // SAFETY: ptr/len point to FFI-owned memory whose lifetime the caller guarantees.
    let bytes = unsafe { core::slice::from_raw_parts(ptr, len) };
    bun_string_jsc::create_utf8_for_js(global_this, bytes)
}

#[unsafe(no_mangle)]
pub(crate) unsafe extern "C" fn Bun__FFI__CString__transcode(
    global: &JSGlobalObject,
    ptr: JSValue,
    byte_offset: JSValue,
    byte_length: JSValue,
) -> JSValue {
    jsc::to_js_host_fn_result(
        global,
        new_cstring(global, ptr, Some(byte_offset), Some(byte_length)),
    )
}

unsafe extern "C" {
    safe fn Bun__FFI__CStringConstructor(global: &JSGlobalObject) -> JSValue;
}

pub(crate) fn to_js(global_object: &JSGlobalObject) -> JSValue {
    let fields: [(&str, jsc::JSHostFn); 8] = [
        ("viewSource", ffi::Bun__FFI__viewSource),
        ("dlopen", ffi::Bun__FFI__dlopen),
        ("callback", ffi::Bun__FFI__callback),
        ("linkSymbols", ffi::Bun__FFI__linkSymbols),
        ("toBuffer", ffi_object::Bun__FFIObject__toBuffer),
        ("toArrayBuffer", ffi_object::Bun__FFIObject__toArrayBuffer),
        ("closeCallback", ffi::Bun__FFI__closeCallback),
        ("cfunction", ffi::Bun__FFI__cfunction),
    ];
    let cell = JSObject::create_empty(global_object, fields.len() + 3);
    let object = cell.to_js();

    for &(name, func) in &fields {
        object.put(
            global_object,
            name.as_bytes(),
            JSFunction::create(global_object, name, func, 1, Default::default()),
        );
    }

    object.put(
        global_object,
        b"CString",
        Bun__FFI__CStringConstructor(global_object),
    );

    FFI__ptr__put(global_object, cell);
    object.put(global_object, b"read", reader::to_js(global_object));

    object
}

pub(crate) mod reader {
    use super::*;

    const READERS: [(&str, jsc::JSHostFn); 12] = [
        ("u8", ffi_object::Bun__FFIObject__readU8),
        ("u16", ffi_object::Bun__FFIObject__readU16),
        ("u32", ffi_object::Bun__FFIObject__readU32),
        ("ptr", ffi_object::Bun__FFIObject__readPtr),
        ("i8", ffi_object::Bun__FFIObject__readI8),
        ("i16", ffi_object::Bun__FFIObject__readI16),
        ("i32", ffi_object::Bun__FFIObject__readI32),
        ("i64", ffi_object::Bun__FFIObject__readI64),
        ("u64", ffi_object::Bun__FFIObject__readU64),
        ("intptr", ffi_object::Bun__FFIObject__readIntptr),
        ("f32", ffi_object::Bun__FFIObject__readF32),
        ("f64", ffi_object::Bun__FFIObject__readF64),
    ];

    /// `Bun.FFI.read`
    pub(crate) fn to_js(global_this: &JSGlobalObject) -> JSValue {
        let object = JSObject::create_empty(global_this, READERS.len()).to_js();
        for &(name, func) in &READERS {
            object.put(
                global_this,
                name.as_bytes(),
                JSFunction::create(global_this, name, func, 2, Default::default()),
            );
        }
        object
    }

    /// The address that `read.*(ptr, byteOffset)` reads.
    #[inline(always)]
    fn address<'a>(
        heap: &JsHeap<'a>,
        ptr: JsLocal<'a>,
        byte_offset: JsLocal<'a>,
    ) -> bindgen::Result<'a, usize> {
        let (first, offset) = (ptr.to_js(), byte_offset.to_js());
        let mut addr = if first.is_number() {
            first.as_ptr_address()
        } else if first.is_big_int() && first.is_big_int_in_uint64_range(1, usize::MAX as u64) {
            first.to_uint64_no_truncate() as usize
        } else {
            return Err(heap.invalid_arguments(format_args!("Expected a pointer")));
        };
        if let Some(number) = offset.get_number() {
            if !number.is_finite() {
                return Err(
                    heap.invalid_arguments(format_args!("byteOffset must be a finite number"))
                );
            }
            let off = offset.to_int64();
            if off < 0 {
                addr =
                    addr.saturating_sub(usize::try_from(off.unsigned_abs()).unwrap_or(usize::MAX));
            } else {
                addr = addr.saturating_add(usize::try_from(off).unwrap_or(usize::MAX));
            }
        } else if !offset.is_empty_or_undefined_or_null() {
            return Err(heap.invalid_arguments(format_args!("Expected number for byteOffset")));
        }
        if addr == 0 {
            return Err(heap.invalid_arguments(format_args!(
                "ptr cannot be zero, that would segfault Bun :("
            )));
        }
        Ok(addr)
    }

    /// Read a `T` from a user-supplied raw address (unaligned).
    ///
    /// Single audited primitive for all `bun:ffi` `read.*` host functions.
    ///
    /// # Safety
    /// `addr` must point to `size_of::<T>()` readable bytes. The address is
    /// JS-supplied and **not validated** — a bad value is UB, matching the
    /// `bun:ffi` contract (an unaligned read of `T` at `addr`).
    #[inline(always)]
    unsafe fn read_unaligned_at<T: Copy>(addr: usize) -> T {
        // SAFETY: precondition delegated to caller (see fn-level Safety doc).
        unsafe { (addr as *const T).read_unaligned() }
    }

    /// The readers whose result is a number. Each passes the address that JavaScript gave to
    /// [`read_unaligned_at`], whose contract is that of `bun:ffi`.
    macro_rules! number_readers {
        ($($name:ident: $type:ty),* $(,)?) => {$(
            pub(crate) fn $name<'a>(
                heap: &JsHeap<'a>,
                ptr: JsLocal<'a>,
                byte_offset: JsLocal<'a>,
            ) -> bindgen::Result<'a, f64> {
                let addr = address(heap, ptr, byte_offset)?;
                let value = unsafe { read_unaligned_at::<$type>(addr) };
                Ok(value as f64)
            }
        )*};
    }

    number_readers!(u8: u8, u16: u16, u32: u32, i8: i8, i16: i16, i32: i32, intptr: i64, f32: f32, f64: f64);

    /// The pointer stored at the address, as a number. Reads by the contract of [`read_unaligned_at`].
    pub(crate) fn ptr<'a>(
        heap: &JsHeap<'a>,
        ptr: JsLocal<'a>,
        byte_offset: JsLocal<'a>,
    ) -> bindgen::Result<'a, f64> {
        let addr = address(heap, ptr, byte_offset)?;
        // SAFETY: see `read_unaligned_at`.
        let value = unsafe { read_unaligned_at::<u64>(addr) };
        Ok(value as f64)
    }

    /// Reads by the contract of [`read_unaligned_at`].
    pub(crate) fn u64<'a>(
        heap: &JsHeap<'a>,
        ptr: JsLocal<'a>,
        byte_offset: JsLocal<'a>,
    ) -> bindgen::Result<'a, u64> {
        let addr = address(heap, ptr, byte_offset)?;
        Ok(unsafe { read_unaligned_at::<u64>(addr) })
    }

    /// Reads by the contract of [`read_unaligned_at`].
    pub(crate) fn i64<'a>(
        cx: &mut JsScope<'a>,
        ptr: JsLocal<'a>,
        byte_offset: JsLocal<'a>,
    ) -> bindgen::Result<'a, JSValue> {
        let addr = address(&cx.heap, ptr, byte_offset)?;
        let value = unsafe { read_unaligned_at::<i64>(addr) };
        Ok(JSValue::from_int64_no_truncate(cx.global(), value)?)
    }
}

pub(crate) fn ptr(global_this: &JSGlobalObject, _: JSValue, arguments: &[JSValue]) -> JSValue {
    if is_removed(Feature::Ffi) {
        let _ = throw_for_removed_feature(global_this, Feature::Ffi);
        return JSValue::ZERO;
    }
    match *arguments {
        [] => ptr_(global_this, JSValue::UNDEFINED, None),
        [value] => ptr_(global_this, value, None),
        [value, byte_offset, ..] => ptr_(global_this, value, Some(byte_offset)),
    }
}

fn ptr_(global_this: &JSGlobalObject, value: JSValue, byte_offset: Option<JSValue>) -> JSValue {
    if value.is_empty() {
        return JSValue::NULL;
    }

    let Some(array_buffer) = value.as_array_buffer(global_this) else {
        return global_this.to_invalid_arguments(format_args!(
            "Expected ArrayBufferView but received {:?}",
            value.js_type()
        ));
    };

    if array_buffer.len == 0 {
        return global_this.to_invalid_arguments(format_args!(
            "ArrayBufferView must have a length > 0. A pointer to empty memory doesn't work"
        ));
    }

    let mut addr: usize = array_buffer.ptr as usize;
    if let Some(off) = byte_offset.filter(|off| !off.is_empty_or_undefined_or_null()) {
        if !off.is_number() {
            return global_this
                .to_invalid_arguments(format_args!("Expected number for byteOffset"));
        }

        let bytei64 = off.to_int64();
        if bytei64 < 0 {
            addr =
                addr.saturating_sub(usize::try_from(bytei64.unsigned_abs()).unwrap_or(usize::MAX));
        } else {
            addr = addr.saturating_add(usize::try_from(bytei64).unwrap_or(usize::MAX));
        }

        if addr > array_buffer.ptr as usize + array_buffer.byte_len as usize {
            return global_this.to_invalid_arguments(format_args!("byteOffset out of bounds"));
        }
    }

    if addr > MAX_ADDRESSABLE_MEMORY {
        return global_this.to_invalid_arguments(format_args!(
            "Pointer is outside max addressible memory, which usually means a bug in your program."
        ));
    }

    if addr == 0 {
        return global_this.to_invalid_arguments(format_args!("Pointer must not be 0"));
    }

    if addr == 0xDEADBEEF || addr == 0xaaaaaaaa || addr == 0xAAAAAAAA {
        return global_this.to_invalid_arguments(format_args!(
            "ptr to invalid memory, that would segfault Bun :("
        ));
    }

    debug_assert!(JSValue::from_ptr_address(addr).as_ptr_address() == addr);

    JSValue::from_ptr_address(addr)
}

/// Resolves `(ptr, byteOffset, byteLength)` to a raw (ptr, len) over caller-owned FFI
/// memory. Consumers borrow it or hand it to a supplied finalizer, never free it from Rust.
fn get_ptr_slice(
    global_this: &JSGlobalObject,
    value: JSValue,
    byte_offset: Option<JSValue>,
    byte_length: Option<JSValue>,
) -> JsResult<(*mut u8, usize)> {
    let num = if value.is_big_int() {
        if !value.is_big_int_in_uint64_range(0, usize::MAX as u64) {
            return Err(global_this.throw_invalid_arguments(format_args!("ptr is out of range.")));
        }
        value.to_uint64_no_truncate() as usize
    } else {
        if (value.get_number()).is_none_or(|it| it < 0.0 || it > usize::MAX as f64) {
            return Err(global_this.throw_invalid_arguments(format_args!("ptr must be a number.")));
        }
        value.as_ptr_address()
    };
    if num == 0 {
        return Err(global_this.throw_invalid_arguments(format_args!(
            "ptr cannot be zero, that would segfault Bun :("
        )));
    }

    let mut addr: usize = num;

    if let Some(byte_off) = byte_offset {
        if let Some(number) = byte_off.get_number() {
            let off = byte_off.to_int64();
            if off < 0 {
                addr =
                    addr.saturating_sub(usize::try_from(off.unsigned_abs()).unwrap_or(usize::MAX));
            } else {
                addr = addr.saturating_add(usize::try_from(off).unwrap_or(usize::MAX));
            }

            if addr == 0 {
                return Err(global_this.throw_invalid_arguments(format_args!(
                    "ptr cannot be zero, that would segfault Bun :("
                )));
            }

            if !number.is_finite() {
                return Err(global_this
                    .throw_invalid_arguments(format_args!("ptr must be a finite number.")));
            }
        } else if !byte_off.is_empty_or_undefined_or_null() {
            return Err(
                global_this.throw_invalid_arguments(format_args!("Expected number for byteOffset"))
            );
        }
    }

    if addr == 0xDEADBEEF || addr == 0xaaaaaaaa || addr == 0xAAAAAAAA {
        return Err(global_this.throw_invalid_arguments(format_args!(
            "ptr to invalid memory, that would segfault Bun :("
        )));
    }

    if let Some(value_length) = byte_length {
        if !value_length.is_empty_or_undefined_or_null() {
            if !value_length.is_number() {
                return Err(
                    global_this.throw_invalid_arguments(format_args!("length must be a number."))
                );
            }

            // NaN and every value in (-1, 1) truncate to 0 and fail this check too.
            let Ok(length @ 1..) = usize::try_from(value_length.to_int64()) else {
                return Err(global_this.throw_invalid_arguments(format_args!(
                    "length must be > 0. This usually means a bug in your code."
                )));
            };

            if length > MAX_ADDRESSABLE_MEMORY {
                return Err(global_this.throw_invalid_arguments(format_args!(
                    "length exceeds max addressable memory. This usually means a bug in your code."
                )));
            }

            return Ok((addr as *mut u8, length));
        }
    }

    // Scan for the NUL terminator.
    // SAFETY: caller asserts `addr` points at a NUL-terminated C string.
    let len = unsafe { bun_core::ffi::cstr(addr as *const core::ffi::c_char) }
        .to_bytes()
        .len();
    Ok((addr as *mut u8, len))
}

fn get_cptr(value: JSValue) -> Option<usize> {
    // pointer to C function
    if value.is_number() {
        let addr = value.as_ptr_address();
        if addr > 0 {
            return Some(addr);
        }
    } else if value.is_big_int() {
        if value.is_big_int_in_uint64_range(1, usize::MAX as u64) {
            return Some(value.to_uint64_no_truncate() as usize);
        }
    }

    None
}

pub(crate) fn to_array_buffer<'a>(
    cx: &mut JsScope<'a>,
    ptr: JsLocal<'a>,
    byte_offset: Option<JsLocal<'a>>,
    byte_length: Option<JsLocal<'a>>,
    deallocator_context: Option<JsLocal<'a>>,
    deallocator: Option<JsLocal<'a>>,
) -> JsResult<JSValue> {
    let global_this = cx.global();
    let (ptr, len) = get_ptr_slice(
        global_this,
        ptr.to_js(),
        byte_offset.map(JsLocal::to_js),
        byte_length.map(JsLocal::to_js),
    )?;
    let mut callback: jsc::JSTypedArrayBytesDeallocator = None;
    let mut ctx: Option<*mut c_void> = None;
    if let Some(callback_value) = deallocator.map(JsLocal::to_js) {
        if let Some(callback_ptr) = get_cptr(callback_value) {
            callback = deallocator_from_addr(callback_ptr);

            if let Some(ctx_value) = deallocator_context.map(JsLocal::to_js) {
                if let Some(ctx_ptr) = get_cptr(ctx_value) {
                    ctx = Some(ctx_ptr as *mut c_void);
                } else if !ctx_value.is_undefined_or_null() {
                    return Err(global_this.throw_invalid_arguments(format_args!(
                        "Expected user data to be a C pointer (number or BigInt)"
                    )));
                }
            }
        } else if !callback_value.is_empty_or_undefined_or_null() {
            return Err(global_this.throw_invalid_arguments(format_args!(
                "Expected callback to be a C pointer (number or BigInt)"
            )));
        }
    } else if let Some(callback_value) = deallocator_context.map(JsLocal::to_js) {
        if let Some(callback_ptr) = get_cptr(callback_value) {
            callback = deallocator_from_addr(callback_ptr);
        } else if !callback_value.is_empty_or_undefined_or_null() {
            return Err(global_this.throw_invalid_arguments(format_args!(
                "Expected callback to be a C pointer (number or BigInt)"
            )));
        }
    }

    let array_buffer = ArrayBuffer {
        ptr,
        len,
        byte_len: len,
        typed_array_type: jsc::JSType::ArrayBuffer,
        ..Default::default()
    };
    // SAFETY: ptr/len came from get_ptr_slice; FFI-owned memory. The
    // `bun:ffi` user asserts the pointer stays valid for the object's
    // lifetime and that their finalization callback/ctx pair, if
    // provided, is sound to invoke once at GC — `toArrayBuffer(ptr,
    // ...)` is an inherently trusting FFI API.
    unsafe {
        array_buffer.to_js_with_context(global_this, ctx.unwrap_or(core::ptr::null_mut()), callback)
    }
}

pub(crate) fn to_buffer<'a>(
    cx: &mut JsScope<'a>,
    ptr: JsLocal<'a>,
    byte_offset: Option<JsLocal<'a>>,
    byte_length: Option<JsLocal<'a>>,
    deallocator_context: Option<JsLocal<'a>>,
    deallocator: Option<JsLocal<'a>>,
) -> JsResult<JSValue> {
    unsafe extern "C" {
        fn JSBuffer__bufferFromPointerInPlace(
            global: *const JSGlobalObject,
            ptr: *mut u8,
            len: usize,
            ctx: *mut c_void,
            deallocator: jsc::JSTypedArrayBytesDeallocator,
        ) -> JSValue;
    }
    let global_this = cx.global();
    let (ptr, len) = get_ptr_slice(
        global_this,
        ptr.to_js(),
        byte_offset.map(JsLocal::to_js),
        byte_length.map(JsLocal::to_js),
    )?;
    let mut callback: jsc::JSTypedArrayBytesDeallocator = None;
    let mut ctx: Option<*mut c_void> = None;
    if let Some(callback_value) = deallocator.map(JsLocal::to_js) {
        if let Some(callback_ptr) = get_cptr(callback_value) {
            callback = deallocator_from_addr(callback_ptr);

            if let Some(ctx_value) = deallocator_context.map(JsLocal::to_js) {
                if let Some(ctx_ptr) = get_cptr(ctx_value) {
                    ctx = Some(ctx_ptr as *mut c_void);
                } else if !ctx_value.is_empty_or_undefined_or_null() {
                    return Err(global_this.throw_invalid_arguments(format_args!(
                        "Expected user data to be a C pointer (number or BigInt)"
                    )));
                }
            }
        } else if !callback_value.is_empty_or_undefined_or_null() {
            return Err(global_this.throw_invalid_arguments(format_args!(
                "Expected callback to be a C pointer (number or BigInt)"
            )));
        }
    } else if let Some(callback_value) = deallocator_context.map(JsLocal::to_js) {
        if let Some(callback_ptr) = get_cptr(callback_value) {
            callback = deallocator_from_addr(callback_ptr);
        } else if !callback_value.is_empty_or_undefined_or_null() {
            return Err(global_this.throw_invalid_arguments(format_args!(
                "Expected callback to be a C pointer (number or BigInt)"
            )));
        }
    }

    // No finalizer means borrow: GC never frees caller-owned storage (oven-sh/bun#35405).
    // SAFETY: ptr/len came from get_ptr_slice; the `bun:ffi` user asserts that this
    // caller-owned FFI memory stays valid for the Buffer's lifetime. `callback`
    // controls disposal (`None` when the storage stays caller-owned).
    // The user also asserts that their callback is sound to invoke once with `ctx`.
    jsc::call_zero_is_throw(global_this, || unsafe {
        JSBuffer__bufferFromPointerInPlace(
            global_this,
            ptr,
            len,
            ctx.unwrap_or(core::ptr::null_mut()),
            callback,
        )
    })
}

pub(crate) fn getter(global_object: &JSGlobalObject, _: &JSObject) -> JSValue {
    to_js(global_object)
}

const MAX_ADDRESSABLE_MEMORY: usize = u56_max();

const fn u56_max() -> usize {
    (1usize << 56) - 1
}

//! `Bun.FFI` / `bun:ffi`.
//!
//! `ABIType` (CType) enum and formatters live in `abi_type`; the `FFI`/
//! `Function` structs, dlopen data path, JSC host-fn entry
//! points, and the full TinyCC compile bodies (`CompileC`,
//! `Function::compile`, `cc`/`linkSymbols`/`callback`) live in `ffi_body`
//! on top of `bun_tcc_sys::State`.

// ─── implementation modules ──────────────────────────────────────────────────

#[path = "ffi_body.rs"]
mod ffi_body;

#[path = "FFIObject.rs"]
pub(crate) mod ffi_object_draft;

// Canonical name (re-exported by `runtime::api`
// as `FFIObject`); the module itself still lives under the draft name because
// `api/BunObject.rs` references `crate::ffi::ffi_object_draft::getter`.

// ─── DOMCall slowpath C-ABI exports ──────────────────────────────────────────
// The C++ DOMJIT side expects a `<class>__<fn>__slowpath` export with
// signature `slowpath(global, this, args_ptr, args_len)`. The body lives in
// `ffi_object_draft::ptr`; this shim is the exported wrapper.
mod dom_call_slowpath {
    use super::ffi_object_draft as ffi_object;
    use crate::jsc::{JSGlobalObject, JSValue};

    // `FFI.ptr` slowpath — body returns bare `JSValue` (errors are values, not
    // exceptions), so no `to_js_host_call` mapping.
    /// The caller is the host function of `ZigGeneratedCode.cpp`, which passes a live global object and a
    /// valid `[JSValue; arguments_len]` span.
    #[unsafe(no_mangle)]
    #[bun_jsc::host_call]
    fn FFI__ptr__slowpath(
        global: *mut JSGlobalObject,
        this_value: JSValue,
        arguments_ptr: *const JSValue,
        arguments_len: usize,
    ) -> JSValue {
        let (global, arguments) = unsafe {
            (
                &*global,
                core::slice::from_raw_parts(arguments_ptr, arguments_len),
            )
        };
        ffi_object::ptr(global, this_value, arguments)
    }
}

/// Get the last dynamic-library loading error message in a cross-platform way.
/// On POSIX systems, this calls `dlerror()`.
/// On Windows, this uses `GetLastError()` and formats the error code.
/// Returns an owned byte string (heap-copied since `dlerror()`'s storage is
/// not stable across calls).
pub(crate) fn get_dl_error() -> Box<[u8]> {
    #[cfg(windows)]
    {
        let err = bun_sys::windows::GetLastError();
        format!("error code {}", err as u32)
            .into_bytes()
            .into_boxed_slice()
    }
    #[cfg(not(windows))]
    {
        // SAFETY: dlerror is safe to call from any thread
        let msg: &[u8] = unsafe {
            let p = libc::dlerror();
            if !p.is_null() {
                bun_core::ffi::cstr(p).to_bytes()
            } else {
                b"unknown error"
            }
        };
        Box::<[u8]>::from(msg)
    }
}

pub(crate) use ffi_body::FFI;

// The full `CompileC`/`Source`/`SymbolsMap`/`StringArray`/`CompilerRT` port
// lives in `ffi_body`; the draft duplicates that used to sit here were unused
// and have been removed.

// ═════════════════════════════════════════════════════════════════════════════
// ABIType — single source of truth lives in abi_type.rs
// ═════════════════════════════════════════════════════════════════════════════
mod abi_type;

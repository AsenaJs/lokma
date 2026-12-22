//! The certificate lists of `node:tls`, its choice of a server name, and its test hooks.

use core::ffi::{CStr, c_char, c_void};

use bun_boringssl::certificate::pem_block;
use bun_boringssl_sys as boring;
use bun_collections::StringSet;
use bun_core::String as BunString;
use bun_jsc::bindgen::{JsCellClass as _, JsHeap, JsLocal, JsScope, Result};
use bun_jsc::{ErrorCode, JSArray, JSArrayBufferView, JSMap, JSValue, MarkedArgumentBuffer};

use crate::crypto::boringssl_jsc::crypto_err_to_js;

unsafe extern "C" {
    fn us_bundled_root_certs_der(certs: *mut *const *const u8, lens: *mut *const usize) -> usize;
    safe fn us_root_extra_certs() -> *const boring::struct_stack_st_X509;
    fn us_root_system_certs(
        lazy: *mut *const boring::X509_LAZY_CERT_SET,
        parsed: *mut *const boring::struct_stack_st_X509,
    );
    fn us_for_each_openssl_default_cert(
        visit: extern "C" fn(*mut c_void, &boring::X509),
        context: *mut c_void,
    );
    fn us_sni_select(
        patterns: *const *const c_char,
        count: usize,
        servername: *const c_char,
    ) -> usize;
    fn us_add_blocked_spki_for_testing(hash: *const u8);
    fn us_add_distrusted_after_spki_for_testing(
        hash: *const u8,
        last_not_before: i64,
        last_not_after: i64,
    );
    safe fn us_clear_blocked_spkis_for_testing();
}

/// `tls.rootCertificates` has lines of 72 and no newline at its end. What OpenSSL writes, which is
/// what every other list holds, has lines of 64 and one.
fn pem_of_der(der: &[u8], bundled: bool) -> Vec<u8> {
    let line_length = if bundled { 72 } else { 64 };
    pem_block(&bun_base64::encode_alloc(der), line_length, !bundled)
}

fn array<'a>(heap: &JsHeap<'a>, pems: &[Vec<u8>]) -> Result<'a, JsLocal<'a, JSArray>> {
    heap.create_array(pems, |heap, pem| {
        Ok(heap.create_utf8_string(pem)?.as_value())
    })
}

fn frozen<'a>(heap: &JsHeap<'a>, pems: &[Vec<u8>]) -> Result<'a, JsLocal<'a>> {
    let array = array(heap, pems)?;
    array.freeze(heap)?;
    Ok(array.as_value())
}

/// Why the `unsafe` here is sound: It stores two arrays of the returned length, which live as long
/// as the process.
pub(crate) fn get_bundled_root_certificates<'a>(heap: &JsHeap<'a>) -> Result<'a, JsLocal<'a>> {
    let mut certs: *const *const u8 = core::ptr::null();
    let mut lens: *const usize = core::ptr::null();
    let pems: Vec<Vec<u8>> = unsafe {
        let count = us_bundled_root_certs_der(&raw mut certs, &raw mut lens);
        let certs = bun_core::ffi::slice(certs, count);
        let lens = bun_core::ffi::slice(lens, count);
        certs
            .iter()
            .zip(lens)
            .map(|(&der, &len)| pem_of_der(bun_core::ffi::slice(der, len), true))
            .collect()
    };
    frozen(heap, &pems)
}

pub(crate) fn load_extra_ca_certificates() {
    us_root_extra_certs();
}

/// Why the `unsafe` here is sound: The stacks of uSockets are built once and never freed.
fn certificates_of(
    stack: *const boring::struct_stack_st_X509,
) -> impl Iterator<Item = &'static boring::X509> {
    let stack = unsafe { stack.as_ref() };
    stack
        .into_iter()
        .flat_map(|stack| (0..).map_while(move |index| boring::sk_X509_value(stack, index)))
}

pub(crate) fn get_extra_ca_certificates<'a>(heap: &JsHeap<'a>) -> Result<'a, JsLocal<'a>> {
    let mut pems = Vec::new();
    for cert in certificates_of(us_root_extra_certs()) {
        let mut pem = boring::MemSink::new().ok_or_else(|| heap.memory_allocation_failed())?;
        if !pem.write_pem(cert) {
            return Err(operation_failed(heap, "X509 to PEM conversion"));
        }
        if pem.contents().is_empty() {
            return Err(operation_failed(heap, "Reading PEM data"));
        }
        pems.push(pem.contents().to_vec());
    }
    frozen(heap, &pems)
}

fn operation_failed<'a>(heap: &JsHeap<'a>, message: &str) -> bun_jsc::bindgen::Error<'a> {
    heap.error_with_code(
        ErrorCode::CRYPTO_OPERATION_FAILED,
        format_args!("{message}"),
    )
}

/// Why the `unsafe` here is sound: It stores two pointers that are null or live as long as the
/// process.
pub(crate) fn get_system_ca_certificates<'a>(heap: &JsHeap<'a>) -> Result<'a, JsLocal<'a>> {
    let mut lazy: *const boring::X509_LAZY_CERT_SET = core::ptr::null();
    let mut parsed: *const boring::struct_stack_st_X509 = core::ptr::null();
    let lazy = unsafe {
        us_root_system_certs(&raw mut lazy, &raw mut parsed);
        lazy.as_ref()
    };
    let mut pems = Vec::new();
    if let Some(set) = lazy {
        let der = (0..boring::X509_LAZY_CERT_SET_num(set)).filter_map(|index| set.der(index));
        pems.extend(der.map(|der| pem_of_der(der, false)));
    }
    for cert in certificates_of(parsed) {
        let mut pem = boring::MemSink::new().ok_or_else(|| heap.memory_allocation_failed())?;
        if pem.write_pem(cert) && !pem.contents().is_empty() {
            pems.push(pem.contents().to_vec());
        }
    }
    frozen(heap, &pems)
}

/// Why the `unsafe` here is sound: `collect` takes the vector that is passed with it as `context`,
/// which nothing else borrows during the walk.
pub(crate) fn get_openssl_default_certificates<'a>(heap: &JsHeap<'a>) -> Result<'a, JsLocal<'a>> {
    extern "C" fn collect(context: *mut c_void, cert: &boring::X509) {
        let pems = unsafe { &mut *context.cast::<Vec<Option<Vec<u8>>>>() };
        pems.push(cert.to_der().map(|der| pem_of_der(&der, false)));
    }
    let mut pems: Vec<Option<Vec<u8>>> = Vec::new();
    unsafe { us_for_each_openssl_default_cert(collect, (&raw mut pems).cast()) };
    let pems: Option<Vec<_>> = pems.into_iter().collect();
    frozen(heap, &pems.ok_or_else(|| heap.memory_allocation_failed())?)
}

enum Input {
    Text(bun_core::Utf8Bytes<'static>),
    View(JSValue),
}

/// Why the PEM blocks of an input could not be read.
enum ReadError {
    OutOfMemory,
    BoringSsl(u32),
}

fn read_certificates(bytes: &[u8], pems: &mut StringSet) -> core::result::Result<(), ReadError> {
    boring::ERR_clear_error();
    let mut input = boring::MemBio::new(bytes).ok_or(ReadError::OutOfMemory)?;
    while let Some(cert) = input.read_pem_certificate() {
        let mut pem = boring::MemSink::new().ok_or(ReadError::OutOfMemory)?;
        if !pem.write_pem(&cert) {
            return Err(ReadError::BoringSsl(boring::ERR_peek_last_error()));
        }
        pems.insert(pem.contents());
    }
    let error = boring::ERR_peek_last_error();
    if error != 0 && !boring::is_end_of_pem(error) {
        return Err(ReadError::BoringSsl(error));
    }
    boring::ERR_clear_error();
    Ok(())
}

pub(crate) fn parse_ca_certificates<'a>(
    cx: &mut JsScope<'a>,
    certs: JsLocal<'a>,
) -> Result<'a, JsLocal<'a>> {
    scopeguard::defer! { boring::ERR_clear_error(); }
    let certs = certs.to_js();
    if !certs.is_object() {
        return Err(cx
            .heap
            .type_error(format_args!("expected an array of certificates")));
    }
    MarkedArgumentBuffer::new(|rooted| {
        let global = cx.global();
        let mut inputs = Vec::new();
        certs.try_for_each(global, |element| {
            rooted.append(element);
            if element.is_string_literal() {
                inputs.push(Input::Text(element.to_utf8(global)?));
                return Ok(());
            }
            if !JSArrayBufferView::is_instance(element) {
                return Err(
                    global.throw_type_error(format_args!("expected a string or ArrayBufferView"))
                );
            }
            match element.as_pinned_arraybuffer(global) {
                Some(view) => view.unpin(),
                None => return Err(detached(global)),
            }
            inputs.push(Input::View(element));
            Ok(())
        })?;

        let mut pems = StringSet::new();
        for input in &inputs {
            let pinned;
            let bytes: &[u8] = match input {
                Input::Text(text) => text,
                Input::View(view) => {
                    let Some(buffer) = view.as_pinned_arraybuffer(global) else {
                        return Err(detached(global).into());
                    };
                    pinned = scopeguard::guard(buffer, |buffer| buffer.unpin());
                    pinned.byte_slice()
                }
            };
            if i32::try_from(bytes.len()).is_err() {
                return Err(global
                    .throw_type_error(format_args!("certificate is too large"))
                    .into());
            }
            match read_certificates(bytes, &mut pems) {
                Ok(()) => {}
                Err(ReadError::OutOfMemory) => return Err(cx.heap.memory_allocation_failed()),
                Err(ReadError::BoringSsl(code)) => {
                    return Err(global.throw_value(crypto_err_to_js(global, code)).into());
                }
            }
        }
        let pems: Vec<Vec<u8>> = pems.keys().iter().map(|pem| pem.to_vec()).collect();
        Ok(array(&cx.heap, &pems)?.as_value())
    })
}

fn detached(global: &bun_jsc::JSGlobalObject) -> bun_jsc::JsError {
    global.throw_type_error(format_args!("certificate buffer is detached"))
}

/// The bytes of a name as they came in a `ClientHello`, which JavaScript has as Latin-1.
fn latin1_of(text: &BunString) -> Vec<u8> {
    if text.is_utf16() {
        (text.utf16().iter())
            .map(|&unit| u8::try_from(unit).unwrap_or(b'?'))
            .collect()
    } else {
        text.latin1().to_vec()
    }
}

/// Why the `unsafe` here is sound: To read the characters of a string runs no JavaScript.
/// `pointers` are `pointers.len()` NUL-terminated strings, as is `servername`.
pub(crate) fn select_server_name<'a>(
    heap: &JsHeap<'a>,
    names: JsLocal<'a>,
    servername: JsLocal<'a>,
) -> Result<'a, JsLocal<'a>> {
    let (Some(names), Some(servername)) = (names.downcast::<JSMap>(), servername.as_string())
    else {
        return Ok(JsLocal::UNDEFINED);
    };
    let global = unsafe { heap.global() };
    let mut servername = latin1_of(&servername.to_js().to_bun_string(global)?);
    servername.push(0);

    let mut patterns = Vec::new();
    let mut values = Vec::new();
    let entries = names.entries(heap);
    while let Some((name, value)) = entries.next(heap) {
        let (Some(name), Some(value)) = (name.as_string(), value) else {
            continue;
        };
        let mut pattern = name.to_js().to_utf8(global)?.into_vec();
        if bun_core::strings::contains_char(&pattern, 0) {
            continue;
        }
        pattern.push(0);
        patterns.push(pattern);
        values.push(value);
    }
    let pointers: Vec<*const c_char> = patterns.iter().map(|p| p.as_ptr().cast()).collect();
    let servername = CStr::from_bytes_until_nul(&servername).expect("it ends with a NUL");
    let selected = unsafe { us_sni_select(pointers.as_ptr(), pointers.len(), servername.as_ptr()) };
    Ok((selected.checked_sub(1))
        .and_then(|index| values.get(index).copied())
        .unwrap_or(JsLocal::UNDEFINED))
}

/// Why the `unsafe` here is sound: A view is looked at, which runs no JavaScript. `hash` is 32
/// bytes, which is what is read.
pub(crate) fn add_blocked_spki_for_testing<'a>(
    heap: &JsHeap<'a>,
    hash: JsLocal<'a>,
    last_not_before: JsLocal<'a>,
    last_not_after: JsLocal<'a>,
) -> Result<'a, ()> {
    let type_error = |message: &str| {
        heap.error_with_code(ErrorCode::INVALID_ARG_TYPE, format_args!("{message}"))
    };
    let global = unsafe { heap.global() };
    let hash = hash.to_js();
    let Some(view) = JSArrayBufferView::is_instance(hash)
        .then(|| hash.as_array_buffer(global))
        .flatten()
    else {
        return Err(type_error("SPKI hash must be a buffer"));
    };
    let Ok(hash) = <[u8; 32]>::try_from(view.byte_slice()) else {
        return Err(heap.error_with_code(
            ErrorCode::OUT_OF_RANGE,
            format_args!("SPKI hash must be 32 bytes"),
        ));
    };
    let last_not_before = last_not_before.to_js();
    if last_not_before.is_undefined() {
        unsafe { us_add_blocked_spki_for_testing(hash.as_ptr()) };
        return Ok(());
    }
    if !last_not_before.is_any_int() {
        return Err(type_error("lastNotBefore must be an integer"));
    }
    let last_not_after = last_not_after.to_js();
    if !last_not_after.is_any_int() {
        return Err(type_error("lastNotAfter must be an integer"));
    }
    unsafe {
        us_add_distrusted_after_spki_for_testing(
            hash.as_ptr(),
            last_not_before.as_number() as i64,
            last_not_after.as_number() as i64,
        )
    };
    Ok(())
}

pub(crate) fn clear_blocked_spkis_for_testing() {
    us_clear_blocked_spkis_for_testing();
}

pub(crate) fn put_boringssl_error_for_testing() {
    boring::put_error_for_testing(boring::ERR_LIB_BN, boring::BN_R_BITS_TOO_SMALL);
}

pub(crate) fn take_boringssl_error_queue_for_testing<'a>(
    heap: &JsHeap<'a>,
) -> Result<'a, JsLocal<'a>> {
    let mut messages = Vec::new();
    loop {
        let error = boring::ERR_get_error();
        if error == 0 {
            break;
        }
        let mut buf = [0u8; 256];
        messages.push(boring::error_string(error, &mut buf).to_vec());
    }
    Ok(array(heap, &messages)?.as_value())
}

//! The C between the glue and native code. It knows the C types of a signature and no JavaScript value: the glue
//! converts them to and from slots of 64 bits.

use super::*;

/// `void JSFunctionCall(void *target, const uint64_t *slot, uint64_t *result)` for one signature.
pub(super) fn call_source(arg_types: &[ABIType], return_type: ABIType) -> Vec<u8> {
    let mut source = Vec::new();
    source.extend_from_slice(
        b"void JSFunctionCall(void *target, const unsigned long long *slot, unsigned long long *result)\n{\n    ",
    );
    if return_type != ABIType::Void {
        source.extend_from_slice(b"*(");
        source.extend_from_slice(return_type.c_type());
        source.extend_from_slice(b" *)result = ");
    }
    source.extend_from_slice(b"((");
    source.extend_from_slice(return_type.c_type());
    source.extend_from_slice(b" (*)(");
    if arg_types.is_empty() {
        source.extend_from_slice(b"void");
    }
    for (i, arg) in arg_types.iter().enumerate() {
        if i > 0 {
            source.extend_from_slice(b", ");
        }
        source.extend_from_slice(arg.c_type());
    }
    source.extend_from_slice(b"))target)(");
    for (i, arg) in arg_types.iter().enumerate() {
        if i > 0 {
            source.extend_from_slice(b", ");
        }
        source.extend_from_slice(b"*(const ");
        source.extend_from_slice(arg.c_type());
        let _ = write!(&mut source, " *)&slot[{i}]");
    }
    source.extend_from_slice(b");\n}\n");
    source
}

/// The C function of one `JSCallback`: it hands its arguments to the glue with the address of `closure`.
pub(super) fn callback_source(
    arg_types: &[ABIType],
    return_type: ABIType,
    closure: usize,
) -> Vec<u8> {
    let mut source = Vec::new();
    source.extend_from_slice(return_type.c_type());
    source.extend_from_slice(b" lokma_ffi_callback(");
    if arg_types.is_empty() {
        source.extend_from_slice(b"void");
    }
    for (i, arg) in arg_types.iter().enumerate() {
        if i > 0 {
            source.extend_from_slice(b", ");
        }
        source.extend_from_slice(arg.c_type());
        let _ = write!(&mut source, " arg{i}");
    }
    let _ = write!(
        &mut source,
        ")\n{{\n    unsigned long long slot[{}];\n    unsigned long long result = 0;\n",
        arg_types.len().max(1)
    );
    for (i, arg) in arg_types.iter().enumerate() {
        let _ = write!(&mut source, "    slot[{i}] = 0;\n    *(");
        source.extend_from_slice(arg.c_type());
        let _ = write!(&mut source, " *)&slot[{i}] = arg{i};\n");
    }
    let _ = write!(
        &mut source,
        "    ((void (*)(void *, const unsigned long long *, unsigned long long *))0x{:x}ULL)((void *)0x{:x}ULL, slot, &result);\n",
        Bun__FFI__enterCallback as *const () as usize, closure
    );
    if return_type != ABIType::Void {
        source.extend_from_slice(b"    return *(");
        source.extend_from_slice(return_type.c_type());
        source.extend_from_slice(b" *)&result;\n");
    }
    source.extend_from_slice(b"}\n");
    source
}

unsafe extern "C" {
    fn Bun__FFI__enterCallback(closure: *mut c_void, slots: *const u64, result: *mut u64);
}

fn compile(
    mut source: Vec<u8>,
    entry: &ZStr,
) -> Result<(NonNull<c_void>, TCC::CompiledCode), Box<[u8]>> {
    source.push(0);
    let config = TCC::Config {
        options: Some(zstr!("-std=c11 -nostdlib -Wl,--export-all-symbols")),
        output_type: TCC::OutputFormat::Memory,
    };
    let messages = TCC::ErrorMessages::default();
    let failed = |fallback: &[u8]| Err(messages.take().pop().unwrap_or_else(|| fallback.into()));
    let Ok(state) = TCC::CompilationContext::init::<false>(&config, &messages) else {
        return failed(b"TinyCC is not available");
    };
    if state
        .compile_string(ZStr::from_slice_with_nul(&source[..]))
        .is_err()
    {
        return failed(b"Failed to compile source code");
    }
    if dangerously_run_without_jit_protections(|| state.relocate()).is_err() {
        return failed(b"tcc_relocate returned a negative value");
    }
    let Some(symbol) = state.get_symbol(entry) else {
        return failed(b"missing generated symbol in source code");
    };
    Ok((symbol, state.into_compiled_code()))
}

/// The types that the glue gave, which are numbers of [`ABIType`].
///
/// # Safety
/// `types` points to `count` bytes, or `count` is 0.
unsafe fn signature(
    types: *const u8,
    count: u32,
    return_type: u8,
) -> Option<(Vec<ABIType>, ABIType)> {
    let types: &[u8] = if count == 0 {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(types, count as usize) }
    };
    let arg_types = types
        .iter()
        .map(|t| ABIType::from_int(i32::from(*t)))
        .collect::<Option<Vec<_>>>()?;
    Some((arg_types, ABIType::from_int(i32::from(return_type))?))
}

/// The call of each signature, which is compiled once and stays for the life of the process.
static CALLS: std::sync::LazyLock<bun_core::Mutex<StringArrayHashMap<usize>>> =
    std::sync::LazyLock::new(Default::default);

/// Null with an exception pending if TinyCC refuses the signature.
///
/// # Safety
/// `types` points to `count` bytes, or `count` is 0.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__FFI__compileCall(
    global: &JSGlobalObject,
    types: *const u8,
    count: u32,
    return_type: u8,
) -> *const c_void {
    let Some((arg_types, return_type)) = (unsafe { signature(types, count, return_type) }) else {
        global.throw(format_args!("bun:ffi: unsupported signature"));
        return core::ptr::null();
    };
    let mut key = vec![return_type as u8];
    key.extend(arg_types.iter().map(|t| *t as u8));
    let mut calls = CALLS.lock();
    if let Some(call) = calls.get(&key) {
        return *call as *const c_void;
    }
    match compile(
        call_source(&arg_types, return_type),
        zstr!("JSFunctionCall"),
    ) {
        Ok((call, code)) => {
            code.leak();
            calls.insert(&key, call.as_ptr() as usize);
            call.as_ptr()
        }
        Err(message) => {
            drop(calls);
            global.throw(format_args!("{}", BStr::new(&message)));
            core::ptr::null()
        }
    }
}

/// The address of the C function of a `JSCallback`, and in `code` what `Bun__FFI__releaseCallbackCode` takes.
/// Null with an exception pending if TinyCC refuses the signature.
///
/// # Safety
/// `types` points to `count` bytes, or `count` is 0, and `code` can be written.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__FFI__compileCallback(
    global: &JSGlobalObject,
    types: *const u8,
    count: u32,
    return_type: u8,
    closure: *mut c_void,
    code: *mut *mut c_void,
) -> *const c_void {
    let Some((arg_types, return_type)) = (unsafe { signature(types, count, return_type) }) else {
        global.throw(format_args!("bun:ffi: unsupported callback signature"));
        return core::ptr::null();
    };
    let source = callback_source(&arg_types, return_type, closure as usize);
    match compile(source, zstr!("lokma_ffi_callback")) {
        Ok((function, compiled)) => {
            unsafe { code.write(bun_core::heap::into_raw(Box::new(compiled)).cast()) };
            function.as_ptr()
        }
        Err(message) => {
            global.throw(format_args!("{}", BStr::new(&message)));
            core::ptr::null()
        }
    }
}

/// Unmaps the machine code of a callback that nothing runs.
///
/// # Safety
/// `code` is what `Bun__FFI__compileCallback` gave, and is given here once.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__FFI__releaseCallbackCode(code: *mut c_void) {
    unsafe { bun_core::heap::destroy(code.cast::<TCC::CompiledCode>()) };
}

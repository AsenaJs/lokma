//! The engine's C functions that report failure by a pending exception or by a sentinel, with safe wrappers.
//!
//! `raw` is the canonical declaration of each of them. A few declarations with reference-typed parameters or
//! `safe fn` also exist elsewhere in `bun_jsc`, both spellings have the same ABI (`&T` is a non-null
//! `*const T`). New code calls `crate::cpp::*` and does not declare them again.
//!
//! Each throwing function has a `pub fn` that opens a [`TopExceptionScope`](crate::TopExceptionScope) or
//! [`ExceptionValidationScope`](crate::ExceptionValidationScope) before the call, asserts that the returned
//! sentinel and the pending exception agree, and returns a [`JsResult`](crate::JsResult). The others get no scope.
//!
//! A wrapper's `unsafe` block is sound because its reference arguments are valid for the call, and because
//! raw-pointer arguments are passed on under the wrapper's own `unsafe fn` contract.
#![allow(
    non_snake_case,
    non_camel_case_types,
    non_upper_case_globals,
    unused_imports,
    unused_unsafe,
    unused_variables,
    dead_code,
    improper_ctypes,
    improper_ctypes_definitions,
    clashing_extern_declarations,
    clippy::missing_safety_doc,
    clippy::not_unsafe_ptr_arg_deref,
    clippy::too_many_arguments
)]

#[allow(dead_code, unreachable_pub, unused)]
pub mod raw {
    #[allow(unused_imports)]
    use super::*;
    unsafe extern "C" {
        pub fn JSMock__hasPendingModulePatches(globalObject: *mut crate::JSGlobalObject) -> bool;
        pub fn JSMock__forgetPendingModulePatches(globalObject: *mut crate::JSGlobalObject);
        pub fn JSMock__clearPendingVitestPatches(globalObject: *mut crate::JSGlobalObject);
        pub fn JSMock__didBeginTestFile(globalObject: *mut crate::JSGlobalObject);
        pub fn JSMock__undoModuleMocksOfTestFile(
            globalObject: *mut crate::JSGlobalObject,
            nextLoadSharesModules: bool,
        );
        pub fn JSMock__hasModulesToEvict(globalObject: *mut crate::JSGlobalObject) -> bool;
        pub fn JSMock__hasHeldImports(globalObject: *mut crate::JSGlobalObject) -> bool;
        pub fn JSMock__releaseHeldImports(globalObject: *mut crate::JSGlobalObject);
        pub fn Bun__WTFStringImpl__destroy(impl_: *mut core::ffi::c_void);
        pub fn BunString__fromJS(
            globalObject: *mut crate::JSGlobalObject,
            encodedValue: crate::JSValue,
            bunString: *mut bun_core::String,
        ) -> bool;
        pub fn BunString__createAtom(
            bytes: *const core::ffi::c_char,
            length: usize,
        ) -> bun_core::String;
        pub fn BunString__tryCreateAtom(
            bytes: *const core::ffi::c_char,
            length: usize,
        ) -> bun_core::String;
        pub fn BunString__createUTF8ForJS(
            globalObject: *mut crate::JSGlobalObject,
            ptr: *const core::ffi::c_char,
            length: usize,
        ) -> crate::JSValue;
        pub fn BunString__transferToJS(
            bunString: *mut bun_core::String,
            globalObject: *mut crate::JSGlobalObject,
        ) -> crate::JSValue;
        pub fn BunString__threadIsolatedCopy(str: *const bun_core::String) -> bun_core::String;
        pub fn BunString__makeThreadShareable(str: *mut bun_core::String);
        pub fn BunString__toJS(
            globalObject: *mut crate::JSGlobalObject,
            bunString: *const bun_core::String,
        ) -> crate::JSValue;
        pub fn BunString__fromUTF16Unitialized(length: usize) -> bun_core::String;
        pub fn BunString__fromLatin1Unitialized(length: usize) -> bun_core::String;
        pub fn BunString__fromLatin1(
            bytes: *const core::ffi::c_char,
            length: usize,
        ) -> bun_core::String;
        pub fn BunString__fromUTF16ToLatin1(bytes: *const u16, length: usize) -> bun_core::String;
        pub fn BunString__fromUTF16(bytes: *const u16, length: usize) -> bun_core::String;
        pub fn BunString__fromBytes(
            bytes: *const core::ffi::c_char,
            length: usize,
        ) -> bun_core::String;
        pub fn BunString__toJSON(
            globalObject: *mut crate::JSGlobalObject,
            bunString: *const bun_core::String,
        ) -> crate::JSValue;
        pub fn BunString__createArray(
            globalObject: *mut crate::JSGlobalObject,
            ptr: *const bun_core::String,
            length: usize,
        ) -> crate::JSValue;
        pub fn WTFStringImpl__isThreadIsolated(wtf: *const core::ffi::c_void) -> bool;
        pub fn WTFStringImpl__isThreadShareable(wtf: *const core::ffi::c_void) -> bool;
        pub fn Bun__WTFStringImpl__ensureHash(str: *mut core::ffi::c_void);
        pub fn Bun__ExposeNodeModuleGlobals(globalObject: *mut crate::JSGlobalObject);
        pub fn Bun__preExecutionBootstrap(globalObject: *mut crate::JSGlobalObject);
        pub fn Bun__applyStackTraceLimitOption(globalObject: *mut crate::JSGlobalObject);
        pub fn Bun__REPL__setupGlobalRequire(
            globalObject: *mut crate::JSGlobalObject,
            cwdPtr: *const u8,
            cwdLen: usize,
        );
        pub fn IPCSerialize(
            global: *mut crate::JSGlobalObject,
            message: crate::JSValue,
            handle: crate::JSValue,
            options: crate::JSValue,
        ) -> crate::JSValue;
        pub fn IPCParse(
            global: *mut crate::JSGlobalObject,
            target: crate::JSValue,
            serialized: crate::JSValue,
            fd: crate::JSValue,
        ) -> crate::JSValue;
        pub fn IPCTagAdvancedBuffers(
            global: *mut crate::JSGlobalObject,
            message: crate::JSValue,
        ) -> crate::JSValue;
        pub fn IPCRestoreAdvancedBuffers(
            global: *mut crate::JSGlobalObject,
            envelope: crate::JSValue,
        ) -> crate::JSValue;
        pub fn Bun__HTTPServerAgent__notifyServerStarted(
            agent: *mut core::ffi::c_void,
            serverId: core::ffi::c_int,
            hotReloadId: core::ffi::c_int,
            address: *const bun_core::String,
            startTime: f64,
            serverInstance: *mut core::ffi::c_void,
        );
        pub fn Bun__HTTPServerAgent__notifyServerStopped(
            agent: *mut core::ffi::c_void,
            serverId: core::ffi::c_int,
            timestamp: f64,
        );
        pub fn Bun__HTTPServerAgent__notifyServerRoutesUpdated(
            agent: *mut core::ffi::c_void,
            serverId: core::ffi::c_int,
            hotReloadId: core::ffi::c_int,
            routes_ptr: *mut core::ffi::c_void,
            routes_len: usize,
        );
        pub fn Bun__hasDeferredWorkNotKeepingEventLoopAlive(
            globalObject: *mut crate::JSGlobalObject,
        ) -> bool;
        pub fn Bun__addToWeakMap(
            globalObject: *mut crate::JSGlobalObject,
            maybeMap: crate::JSValue,
            key: crate::JSValue,
            value: crate::JSValue,
        ) -> crate::JSValue;
        pub fn Bun__callInAsyncLocalStores(
            lexicalGlobalObject: *mut crate::JSGlobalObject,
            function: crate::JSValue,
            stores: crate::JSValue,
            arguments: *const crate::JSValue,
            count: usize,
        ) -> crate::JSValue;
        pub fn JSC__JSValue__toZigException(
            jsException: crate::JSValue,
            global: *mut crate::JSGlobalObject,
            exception: *mut crate::zig_exception::ZigException,
        );
        pub fn Bun__evictUnfinishedModules(
            globalObject: *mut crate::JSGlobalObject,
        ) -> bun_core::String;
        pub fn Bun__hasJobsForCheckpoint(globalObject: *mut crate::JSGlobalObject) -> bool;
        pub fn Bun__createArrayBufferForCopy(
            globalObject: *mut crate::JSGlobalObject,
            ptr: *const core::ffi::c_void,
            len: usize,
        ) -> crate::JSValue;
        pub fn Bun__createUint8ArrayForCopy(
            globalObject: *mut crate::JSGlobalObject,
            ptr: *const core::ffi::c_void,
            len: usize,
            isBuffer: bool,
        ) -> crate::JSValue;
        pub fn JSC__JSGlobalObject__addGc(globalObject: *mut crate::JSGlobalObject);
        pub fn JSC__JSGlobalObject__jsDateNow(globalObject: *mut crate::JSGlobalObject) -> f64;
        pub fn JSC__JSGlobalObject__reload(arg0: *mut crate::JSGlobalObject);
        pub fn EncodedSlice__toJSONObject(
            strPtr: *const bun_core::EncodedSlice,
            globalObject: *mut crate::JSGlobalObject,
        ) -> crate::JSValue;
        pub fn EncodedSlice__toExternalValue(
            arg0: *const bun_core::EncodedSlice,
            arg1: *mut crate::JSGlobalObject,
        ) -> crate::JSValue;
        pub fn JSC__JSPromise__reject(
            arg0: *mut crate::JSPromise,
            globalObject: *mut crate::JSGlobalObject,
            JSValue2: crate::JSValue,
        );
        pub fn JSC__JSPromise__rejectAsHandled(
            arg0: *mut crate::JSPromise,
            arg1: *mut crate::JSGlobalObject,
            JSValue2: crate::JSValue,
        );
        pub fn JSC__JSPromise__resolve(
            arg0: *mut crate::JSPromise,
            arg1: *mut crate::JSGlobalObject,
            JSValue2: crate::JSValue,
        );
        pub fn JSC__JSPromise__result(
            promise: *mut crate::JSPromise,
            arg1: *mut crate::VM,
        ) -> crate::JSValue;
        pub fn JSC__JSPromise__status(arg0: *const crate::JSPromise) -> u32;
        pub fn JSC__JSPromise__setHandled(promise: *mut crate::JSPromise);
        pub fn JSC__JSPromise__pipeFrom(
            promise: *mut crate::JSPromise,
            globalObject: *mut crate::JSGlobalObject,
            from: *mut crate::JSPromise,
        );
        pub fn JSC__JSValue__isAnyInt(JSValue0: crate::JSValue) -> bool;
        pub fn JSC__JSValue__isBigInt(JSValue0: crate::JSValue) -> bool;
        pub fn JSC__JSValue__isLiveCell(JSValue0: crate::JSValue) -> bool;
        pub fn JSC__JSValue__putMayBeIndex(
            target: crate::JSValue,
            globalObject: *mut crate::JSGlobalObject,
            key: *const bun_core::String,
            value: crate::JSValue,
        );
        pub fn JSC__JSValue__isCallable(JSValue0: crate::JSValue) -> bool;
        pub fn JSC__JSValue__isHeapBigInt(JSValue0: crate::JSValue) -> bool;
        pub fn JSC__JSValue__isPrimitive(JSValue0: crate::JSValue) -> bool;
        pub fn JSC__JSValue__isSymbol(JSValue0: crate::JSValue) -> bool;
        pub fn JSC__JSValue__isUInt32AsAnyInt(JSValue0: crate::JSValue) -> bool;
        pub fn JSC__JSValue__jsEmptyString(arg0: *mut crate::JSGlobalObject) -> crate::JSValue;
        pub fn JSC__JSValue__toInt64(val: crate::JSValue) -> i64;
        pub fn JSC__JSValue__getIfPropertyExistsImpl(
            JSValue0: crate::JSValue,
            globalObject: *mut crate::JSGlobalObject,
            arg1: *const u8,
            arg2: usize,
        ) -> crate::JSValue;
        pub fn JSC__JSValue__coerceToInt32(
            JSValue0: crate::JSValue,
            arg1: *mut crate::JSGlobalObject,
        ) -> i32;
        pub fn JSC__JSValue__coerceToInt64(
            JSValue0: crate::JSValue,
            arg1: *mut crate::JSGlobalObject,
        ) -> i64;
        pub fn JSC__JSValue__toStringOrNull(
            JSValue0: crate::JSValue,
            arg1: *mut crate::JSGlobalObject,
        ) -> *mut crate::JSString;
        pub fn JSC__JSValue__toMatch(
            regexValue: crate::JSValue,
            global: *mut crate::JSGlobalObject,
            value: crate::JSValue,
        ) -> bool;
        pub fn JSC__JSValue__getName(
            JSValue0: crate::JSValue,
            globalObject: *mut crate::JSGlobalObject,
            arg2: *mut bun_core::String,
        );
        pub fn JSC__JSGlobalObject__throwTerminationException(
            globalObject: *mut crate::JSGlobalObject,
        );
        pub fn JSC__JSGlobalObject__hasPendingTerminationException(
            globalObject: *mut crate::JSGlobalObject,
        ) -> bool;
        pub fn JSC__isBigIntInUInt64Range(value: crate::JSValue, max: u64, min: u64) -> bool;
        pub fn JSC__isBigIntInInt64Range(value: crate::JSValue, max: i64, min: i64) -> bool;
        pub fn JSC__JSValue__isConstructor(JSValue0: crate::JSValue) -> bool;
        pub fn Bun__parseDate(
            globalObject: *mut crate::JSGlobalObject,
            str: *const bun_core::String,
        ) -> f64;
        pub fn Bun__gregorianDateTimeToMS(
            globalObject: *mut crate::JSGlobalObject,
            year: core::ffi::c_int,
            month: core::ffi::c_int,
            day: core::ffi::c_int,
            hour: core::ffi::c_int,
            minute: core::ffi::c_int,
            second: core::ffi::c_int,
            millisecond: core::ffi::c_int,
            localTime: bool,
        ) -> f64;
        pub fn Bun__msToGregorianDateTime(
            globalObject: *mut crate::JSGlobalObject,
            ms: f64,
            localTime: bool,
            year: *mut core::ffi::c_int,
            month: *mut core::ffi::c_int,
            day: *mut core::ffi::c_int,
            hour: *mut core::ffi::c_int,
            minute: *mut core::ffi::c_int,
            second: *mut core::ffi::c_int,
            weekday: *mut core::ffi::c_int,
        );
        pub fn Bun__resolveTimeZoneID(name: *const u8, len: usize) -> u32;
        pub fn Bun__localTimeZoneID(globalObject: *mut crate::JSGlobalObject) -> u32;
        pub fn Bun__processTimeZoneID() -> u32;
        pub fn Bun__utcOffsetNanosecondsInZone(ms: i64, tzID: u32) -> i64;
        pub fn Bun__msToGregorianDateTimeInZone(
            globalObject: *mut crate::JSGlobalObject,
            ms: f64,
            tzID: u32,
            year: *mut core::ffi::c_int,
            month: *mut core::ffi::c_int,
            day: *mut core::ffi::c_int,
            hour: *mut core::ffi::c_int,
            minute: *mut core::ffi::c_int,
            second: *mut core::ffi::c_int,
            weekday: *mut core::ffi::c_int,
        );
        pub fn Bun__gregorianDateTimeToMSInZone(
            globalObject: *mut crate::JSGlobalObject,
            year: core::ffi::c_int,
            month: core::ffi::c_int,
            day: core::ffi::c_int,
            hour: core::ffi::c_int,
            minute: core::ffi::c_int,
            second: core::ffi::c_int,
            millisecond: core::ffi::c_int,
            tzID: u32,
        ) -> f64;
        pub fn Bun__Temporal__fromDateTimeLiteral(
            globalObject: *mut crate::JSGlobalObject,
            text: *const u8,
            len: usize,
            kind: u8,
        ) -> crate::JSValue;
        pub fn Bun__JSValue__temporalType(encodedValue: crate::JSValue) -> crate::TemporalType;
        pub fn Bun__Temporal__toTOMLDateTime(
            globalObject: *mut crate::JSGlobalObject,
            encodedValue: crate::JSValue,
            temporalType: crate::TemporalType,
            buf: *mut u8,
            bufLen: usize,
        ) -> i32;
        pub fn JSC__JSMap__create(arg0: *mut crate::JSGlobalObject) -> crate::JSValue;
        pub fn JSC__JSMap__get(
            map: *mut crate::JSMap,
            arg1: *mut crate::JSGlobalObject,
            JSValue2: crate::JSValue,
        ) -> crate::JSValue;
        pub fn JSC__JSMap__has(
            map: *mut crate::JSMap,
            arg1: *mut crate::JSGlobalObject,
            JSValue2: crate::JSValue,
        ) -> bool;
        pub fn JSC__JSMap__remove(
            map: *mut crate::JSMap,
            arg1: *mut crate::JSGlobalObject,
            JSValue2: crate::JSValue,
        ) -> bool;
        pub fn JSC__JSMap__clear(map: *mut crate::JSMap, arg1: *mut crate::JSGlobalObject);
        pub fn JSC__JSMap__set(
            map: *mut crate::JSMap,
            arg1: *mut crate::JSGlobalObject,
            JSValue2: crate::JSValue,
            JSValue3: crate::JSValue,
        );
        pub fn JSC__JSMap__size(map: *mut crate::JSMap) -> u32;
        pub fn JSC__CustomGetterSetter__isGetterNull(
            gettersetter: *mut crate::CustomGetterSetter,
        ) -> bool;
        pub fn JSC__CustomGetterSetter__isSetterNull(
            gettersetter: *mut crate::CustomGetterSetter,
        ) -> bool;
        pub fn JSC__SourceProvider__deref(provider: *mut crate::SourceProvider);
        pub fn Bun__RETURN_IF_EXCEPTION(globalObject: *mut crate::JSGlobalObject) -> bool;
        pub fn Bun__JSValue__bind(
            functionToBindEncoded: crate::JSValue,
            globalObject: *mut crate::JSGlobalObject,
            bindThisArgEncoded: crate::JSValue,
            name: *const bun_core::String,
            length: f64,
            args: *mut crate::JSValue,
            args_len: usize,
        ) -> crate::JSValue;
        pub fn Bun__JSBoundFunction__boundThis(value: crate::JSValue) -> crate::JSValue;
        pub fn Bun__JSValue__setPrototypeDirect(
            valueEncoded: crate::JSValue,
            prototypeEncoded: crate::JSValue,
            globalObject: *mut crate::JSGlobalObject,
        );
        pub fn JSC__JSGlobalObject__getCallerLineNumber(
            globalObject: *mut crate::JSGlobalObject,
        ) -> core::ffi::c_uint;
        pub fn Bun__REPL__evaluate(
            globalObject: *mut crate::JSGlobalObject,
            sourcePtr: *const u8,
            sourceLen: usize,
            filenamePtr: *const u8,
            filenameLen: usize,
            exception: *mut crate::JSValue,
        ) -> crate::JSValue;
        pub fn Bun__REPL__getCompletions(
            globalObject: *mut crate::JSGlobalObject,
            targetValue: crate::JSValue,
            prefixPtr: *const u8,
            prefixLen: usize,
        ) -> crate::JSValue;
        pub fn Bun__REPL__getProperty(
            globalObject: *mut crate::JSGlobalObject,
            baseValue: crate::JSValue,
            namePtr: *const u8,
            nameLen: usize,
        ) -> crate::JSValue;
        pub fn Bun__ramSize() -> usize;
        pub fn Bun__FakeTimers__createFunction(
            globalObject: *mut crate::JSGlobalObject,
            function: u8,
        ) -> crate::JSValue;
        pub fn Bun__FakeTimers__createPerformance(
            globalObject: *mut crate::JSGlobalObject,
            original: crate::JSValue,
            timeOrigin: f64,
        ) -> crate::JSValue;
        pub fn Bun__FakeTimers__loadNodeTimers(globalObject: *mut crate::JSGlobalObject);
        pub fn Bun__FakeTimers__processObject(
            globalObject: *mut crate::JSGlobalObject,
        ) -> crate::JSValue;
        pub fn Bun__FakeTimers__dateConstructor(
            globalObject: *mut crate::JSGlobalObject,
        ) -> crate::JSValue;
        pub fn Bun__FakeTimers__overriddenDateNow(globalObject: *mut crate::JSGlobalObject) -> f64;
        pub fn Bun__FakeTimers__postStep(globalObject: *mut crate::JSGlobalObject, id: u32);
    }
}

#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSMock__hasPendingModulePatches(globalObject: &crate::JSGlobalObject) -> bool {
    unsafe { raw::JSMock__hasPendingModulePatches(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSMock__forgetPendingModulePatches(globalObject: &crate::JSGlobalObject) {
    unsafe { raw::JSMock__forgetPendingModulePatches(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSMock__clearPendingVitestPatches(globalObject: &crate::JSGlobalObject) {
    unsafe { raw::JSMock__clearPendingVitestPatches(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSMock__didBeginTestFile(globalObject: &crate::JSGlobalObject) {
    unsafe { raw::JSMock__didBeginTestFile(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSMock__undoModuleMocksOfTestFile(
    globalObject: &crate::JSGlobalObject,
    nextLoadSharesModules: bool,
) {
    unsafe {
        raw::JSMock__undoModuleMocksOfTestFile(
            core::ptr::from_ref(globalObject).cast_mut(),
            nextLoadSharesModules,
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSMock__hasModulesToEvict(globalObject: &crate::JSGlobalObject) -> bool {
    unsafe { raw::JSMock__hasModulesToEvict(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSMock__hasHeldImports(globalObject: &crate::JSGlobalObject) -> bool {
    unsafe { raw::JSMock__hasHeldImports(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSMock__releaseHeldImports(globalObject: &crate::JSGlobalObject) {
    unsafe { raw::JSMock__releaseHeldImports(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::Bun__WTFStringImpl__destroy;
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn BunString__fromJS(
    globalObject: &crate::JSGlobalObject,
    encodedValue: crate::JSValue,
    bunString: &mut bun_core::String,
) -> bool {
    unsafe {
        raw::BunString__fromJS(
            core::ptr::from_ref(globalObject).cast_mut(),
            encodedValue,
            bunString,
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::BunString__createAtom;
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::BunString__tryCreateAtom;
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn BunString__createUTF8ForJS(
    globalObject: &crate::JSGlobalObject,
    ptr: &[u8],
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v = unsafe {
        raw::BunString__createUTF8ForJS(
            core::ptr::from_ref(globalObject).cast_mut(),
            ptr.as_ptr().cast(),
            ptr.len(),
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn BunString__transferToJS(
    bunString: &mut bun_core::String,
    globalObject: &crate::JSGlobalObject,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v = unsafe {
        raw::BunString__transferToJS(bunString, core::ptr::from_ref(globalObject).cast_mut())
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::BunString__makeThreadShareable;
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::BunString__threadIsolatedCopy;
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn BunString__toJS(
    globalObject: &crate::JSGlobalObject,
    bunString: &bun_core::String,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v =
        unsafe { raw::BunString__toJS(core::ptr::from_ref(globalObject).cast_mut(), bunString) };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn BunString__fromUTF16Unitialized(length: usize) -> bun_core::String {
    unsafe { raw::BunString__fromUTF16Unitialized(length) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn BunString__fromLatin1Unitialized(length: usize) -> bun_core::String {
    unsafe { raw::BunString__fromLatin1Unitialized(length) }
}
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::BunString__fromBytes;
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::BunString__fromLatin1;
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::BunString__fromUTF16;
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::BunString__fromUTF16ToLatin1;
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn BunString__toJSON(
    globalObject: &crate::JSGlobalObject,
    bunString: &bun_core::String,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v =
        unsafe { raw::BunString__toJSON(core::ptr::from_ref(globalObject).cast_mut(), bunString) };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn BunString__createArray(
    globalObject: &crate::JSGlobalObject,
    ptr: &[bun_core::String],
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v = unsafe {
        raw::BunString__createArray(
            core::ptr::from_ref(globalObject).cast_mut(),
            ptr.as_ptr().cast(),
            ptr.len(),
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::Bun__WTFStringImpl__ensureHash;
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::WTFStringImpl__isThreadIsolated;
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::WTFStringImpl__isThreadShareable;
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__ExposeNodeModuleGlobals(globalObject: &crate::JSGlobalObject) {
    unsafe { raw::Bun__ExposeNodeModuleGlobals(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__preExecutionBootstrap(globalObject: &crate::JSGlobalObject) {
    unsafe { raw::Bun__preExecutionBootstrap(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__applyStackTraceLimitOption(globalObject: &crate::JSGlobalObject) {
    unsafe { raw::Bun__applyStackTraceLimitOption(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__REPL__setupGlobalRequire(
    globalObject: &crate::JSGlobalObject,
    cwdPtr: &[u8],
) -> crate::JsResult<()> {
    crate::top_scope!(__scope, globalObject);
    let __r = unsafe {
        raw::Bun__REPL__setupGlobalRequire(
            core::ptr::from_ref(globalObject).cast_mut(),
            cwdPtr.as_ptr().cast(),
            cwdPtr.len(),
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn IPCSerialize(
    global: &crate::JSGlobalObject,
    message: crate::JSValue,
    handle: crate::JSValue,
    options: crate::JSValue,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, global);
    let __v = unsafe {
        raw::IPCSerialize(
            core::ptr::from_ref(global).cast_mut(),
            message,
            handle,
            options,
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(global))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn IPCParse(
    global: &crate::JSGlobalObject,
    target: crate::JSValue,
    serialized: crate::JSValue,
    fd: crate::JSValue,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, global);
    let __v = unsafe {
        raw::IPCParse(
            core::ptr::from_ref(global).cast_mut(),
            target,
            serialized,
            fd,
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(global))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn IPCTagAdvancedBuffers(
    global: &crate::JSGlobalObject,
    message: crate::JSValue,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, global);
    let __v =
        unsafe { raw::IPCTagAdvancedBuffers(core::ptr::from_ref(global).cast_mut(), message) };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(global))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn IPCRestoreAdvancedBuffers(
    global: &crate::JSGlobalObject,
    envelope: crate::JSValue,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, global);
    let __v =
        unsafe { raw::IPCRestoreAdvancedBuffers(core::ptr::from_ref(global).cast_mut(), envelope) };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(global))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::Bun__HTTPServerAgent__notifyServerRoutesUpdated;
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::Bun__HTTPServerAgent__notifyServerStarted;
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::Bun__HTTPServerAgent__notifyServerStopped;
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__hasDeferredWorkNotKeepingEventLoopAlive(globalObject: &crate::JSGlobalObject) -> bool {
    unsafe {
        raw::Bun__hasDeferredWorkNotKeepingEventLoopAlive(
            core::ptr::from_ref(globalObject).cast_mut(),
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__addToWeakMap(
    globalObject: &crate::JSGlobalObject,
    maybeMap: crate::JSValue,
    key: crate::JSValue,
    value: crate::JSValue,
) -> crate::JSValue {
    unsafe {
        raw::Bun__addToWeakMap(
            core::ptr::from_ref(globalObject).cast_mut(),
            maybeMap,
            key,
            value,
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub unsafe fn Bun__callInAsyncLocalStores(
    lexicalGlobalObject: &crate::JSGlobalObject,
    function: crate::JSValue,
    stores: crate::JSValue,
    arguments: *const crate::JSValue,
    count: usize,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, lexicalGlobalObject);
    let __v = unsafe {
        raw::Bun__callInAsyncLocalStores(
            core::ptr::from_ref(lexicalGlobalObject).cast_mut(),
            function,
            stores,
            arguments,
            count,
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(lexicalGlobalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub unsafe fn JSC__JSValue__toZigException(
    jsException: crate::JSValue,
    global: &crate::JSGlobalObject,
    exception: *mut crate::zig_exception::ZigException,
) -> crate::JsResult<()> {
    crate::top_scope!(__scope, global);
    let __r = unsafe {
        raw::JSC__JSValue__toZigException(
            jsException,
            core::ptr::from_ref(global).cast_mut(),
            exception,
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__evictUnfinishedModules(globalObject: &crate::JSGlobalObject) -> bun_core::String {
    unsafe { raw::Bun__evictUnfinishedModules(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__hasJobsForCheckpoint(globalObject: &crate::JSGlobalObject) -> bool {
    unsafe { raw::Bun__hasJobsForCheckpoint(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__createArrayBufferForCopy(
    globalObject: &crate::JSGlobalObject,
    ptr: &[u8],
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v = unsafe {
        raw::Bun__createArrayBufferForCopy(
            core::ptr::from_ref(globalObject).cast_mut(),
            ptr.as_ptr().cast(),
            ptr.len(),
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__createUint8ArrayForCopy(
    globalObject: &crate::JSGlobalObject,
    ptr: &[u8],
    isBuffer: bool,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v = unsafe {
        raw::Bun__createUint8ArrayForCopy(
            core::ptr::from_ref(globalObject).cast_mut(),
            ptr.as_ptr().cast(),
            ptr.len(),
            isBuffer,
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSGlobalObject__addGc(globalObject: &crate::JSGlobalObject) {
    unsafe { raw::JSC__JSGlobalObject__addGc(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSGlobalObject__jsDateNow(globalObject: &crate::JSGlobalObject) -> f64 {
    unsafe { raw::JSC__JSGlobalObject__jsDateNow(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSGlobalObject__reload(arg0: &crate::JSGlobalObject) -> crate::JsResult<()> {
    crate::top_scope!(__scope, arg0);
    let __r = unsafe { raw::JSC__JSGlobalObject__reload(core::ptr::from_ref(arg0).cast_mut()) };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn EncodedSlice__toJSONObject(
    strPtr: &bun_core::EncodedSlice,
    globalObject: &crate::JSGlobalObject,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v = unsafe {
        raw::EncodedSlice__toJSONObject(strPtr, core::ptr::from_ref(globalObject).cast_mut())
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::EncodedSlice__toExternalValue;
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSPromise__reject(
    arg0: &crate::JSPromise,
    globalObject: &crate::JSGlobalObject,
    JSValue2: crate::JSValue,
) -> crate::JsResult<()> {
    crate::top_scope!(__scope, globalObject);
    let __r = unsafe {
        raw::JSC__JSPromise__reject(
            core::ptr::from_ref(arg0).cast_mut(),
            core::ptr::from_ref(globalObject).cast_mut(),
            JSValue2,
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSPromise__rejectAsHandled(
    arg0: &crate::JSPromise,
    arg1: &crate::JSGlobalObject,
    JSValue2: crate::JSValue,
) -> crate::JsResult<()> {
    crate::top_scope!(__scope, arg1);
    let __r = unsafe {
        raw::JSC__JSPromise__rejectAsHandled(
            core::ptr::from_ref(arg0).cast_mut(),
            core::ptr::from_ref(arg1).cast_mut(),
            JSValue2,
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSPromise__resolve(
    arg0: &crate::JSPromise,
    arg1: &crate::JSGlobalObject,
    JSValue2: crate::JSValue,
) -> crate::JsResult<()> {
    crate::top_scope!(__scope, arg1);
    let __r = unsafe {
        raw::JSC__JSPromise__resolve(
            core::ptr::from_ref(arg0).cast_mut(),
            core::ptr::from_ref(arg1).cast_mut(),
            JSValue2,
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSPromise__result(promise: &crate::JSPromise, arg1: &crate::VM) -> crate::JSValue {
    unsafe {
        raw::JSC__JSPromise__result(
            core::ptr::from_ref(promise).cast_mut(),
            core::ptr::from_ref(arg1).cast_mut(),
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSPromise__status(arg0: &crate::JSPromise) -> u32 {
    unsafe { raw::JSC__JSPromise__status(core::ptr::from_ref(arg0)) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSPromise__setHandled(promise: &crate::JSPromise) {
    unsafe { raw::JSC__JSPromise__setHandled(core::ptr::from_ref(promise).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSPromise__pipeFrom(
    promise: &crate::JSPromise,
    globalObject: &crate::JSGlobalObject,
    from: &crate::JSPromise,
) {
    unsafe {
        raw::JSC__JSPromise__pipeFrom(
            core::ptr::from_ref(promise).cast_mut(),
            core::ptr::from_ref(globalObject).cast_mut(),
            core::ptr::from_ref(from).cast_mut(),
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__isAnyInt(JSValue0: crate::JSValue) -> bool {
    unsafe { raw::JSC__JSValue__isAnyInt(JSValue0) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__isBigInt(JSValue0: crate::JSValue) -> bool {
    unsafe { raw::JSC__JSValue__isBigInt(JSValue0) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__isLiveCell(JSValue0: crate::JSValue) -> bool {
    unsafe { raw::JSC__JSValue__isLiveCell(JSValue0) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub unsafe fn JSC__JSValue__putMayBeIndex(
    target: crate::JSValue,
    globalObject: &crate::JSGlobalObject,
    key: *const bun_core::String,
    value: crate::JSValue,
) -> crate::JsResult<()> {
    crate::top_scope!(__scope, globalObject);
    let __r = unsafe {
        raw::JSC__JSValue__putMayBeIndex(
            target,
            core::ptr::from_ref(globalObject).cast_mut(),
            key,
            value,
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__isCallable(JSValue0: crate::JSValue) -> bool {
    unsafe { raw::JSC__JSValue__isCallable(JSValue0) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__isHeapBigInt(JSValue0: crate::JSValue) -> bool {
    unsafe { raw::JSC__JSValue__isHeapBigInt(JSValue0) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__isPrimitive(JSValue0: crate::JSValue) -> bool {
    unsafe { raw::JSC__JSValue__isPrimitive(JSValue0) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__isSymbol(JSValue0: crate::JSValue) -> bool {
    unsafe { raw::JSC__JSValue__isSymbol(JSValue0) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__isUInt32AsAnyInt(JSValue0: crate::JSValue) -> bool {
    unsafe { raw::JSC__JSValue__isUInt32AsAnyInt(JSValue0) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__jsEmptyString(arg0: &crate::JSGlobalObject) -> crate::JSValue {
    unsafe { raw::JSC__JSValue__jsEmptyString(core::ptr::from_ref(arg0).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__toInt64(val: crate::JSValue) -> i64 {
    unsafe { raw::JSC__JSValue__toInt64(val) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub unsafe fn JSC__JSValue__getIfPropertyExistsImpl(
    JSValue0: crate::JSValue,
    globalObject: &crate::JSGlobalObject,
    arg1: *const u8,
    arg2: usize,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v = unsafe {
        raw::JSC__JSValue__getIfPropertyExistsImpl(
            JSValue0,
            core::ptr::from_ref(globalObject).cast_mut(),
            arg1,
            arg2,
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__coerceToInt32(
    JSValue0: crate::JSValue,
    arg1: &crate::JSGlobalObject,
) -> crate::JsResult<i32> {
    crate::top_scope!(__scope, arg1);
    let __r =
        unsafe { raw::JSC__JSValue__coerceToInt32(JSValue0, core::ptr::from_ref(arg1).cast_mut()) };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__coerceToInt64(
    JSValue0: crate::JSValue,
    arg1: &crate::JSGlobalObject,
) -> crate::JsResult<i64> {
    crate::top_scope!(__scope, arg1);
    let __r =
        unsafe { raw::JSC__JSValue__coerceToInt64(JSValue0, core::ptr::from_ref(arg1).cast_mut()) };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__toStringOrNull(
    JSValue0: crate::JSValue,
    arg1: &crate::JSGlobalObject,
) -> crate::JsResult<core::ptr::NonNull<crate::JSString>> {
    crate::validation_scope!(__scope, arg1);
    let __v = unsafe {
        raw::JSC__JSValue__toStringOrNull(JSValue0, core::ptr::from_ref(arg1).cast_mut())
    };
    __scope.assert_exception_presence_matches(__v.is_null());
    if __v.is_null() {
        Err(crate::top_exception_scope::thrown(arg1))
    } else {
        Ok(unsafe { core::ptr::NonNull::new_unchecked(__v) })
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__toMatch(
    regexValue: crate::JSValue,
    global: &crate::JSGlobalObject,
    value: crate::JSValue,
) -> crate::JsResult<bool> {
    crate::top_scope!(__scope, global);
    let __r = unsafe {
        raw::JSC__JSValue__toMatch(regexValue, core::ptr::from_ref(global).cast_mut(), value)
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub unsafe fn JSC__JSValue__getName(
    JSValue0: crate::JSValue,
    globalObject: &crate::JSGlobalObject,
    arg2: *mut bun_core::String,
) -> crate::JsResult<()> {
    crate::top_scope!(__scope, globalObject);
    let __r = unsafe {
        raw::JSC__JSValue__getName(JSValue0, core::ptr::from_ref(globalObject).cast_mut(), arg2)
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSGlobalObject__throwTerminationException(
    globalObject: &crate::JSGlobalObject,
) -> crate::JsResult<()> {
    crate::top_scope!(__scope, globalObject);
    let __r = unsafe {
        raw::JSC__JSGlobalObject__throwTerminationException(
            core::ptr::from_ref(globalObject).cast_mut(),
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSGlobalObject__hasPendingTerminationException(
    globalObject: &crate::JSGlobalObject,
) -> bool {
    unsafe {
        raw::JSC__JSGlobalObject__hasPendingTerminationException(
            core::ptr::from_ref(globalObject).cast_mut(),
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__isBigIntInUInt64Range(value: crate::JSValue, max: u64, min: u64) -> bool {
    unsafe { raw::JSC__isBigIntInUInt64Range(value, max, min) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__isBigIntInInt64Range(value: crate::JSValue, max: i64, min: i64) -> bool {
    unsafe { raw::JSC__isBigIntInInt64Range(value, max, min) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSValue__isConstructor(JSValue0: crate::JSValue) -> bool {
    unsafe { raw::JSC__JSValue__isConstructor(JSValue0) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__parseDate(
    globalObject: &crate::JSGlobalObject,
    str: &bun_core::String,
) -> crate::JsResult<f64> {
    crate::top_scope!(__scope, globalObject);
    let __r = unsafe { raw::Bun__parseDate(core::ptr::from_ref(globalObject).cast_mut(), str) };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__gregorianDateTimeToMS(
    globalObject: &crate::JSGlobalObject,
    year: core::ffi::c_int,
    month: core::ffi::c_int,
    day: core::ffi::c_int,
    hour: core::ffi::c_int,
    minute: core::ffi::c_int,
    second: core::ffi::c_int,
    millisecond: core::ffi::c_int,
    localTime: bool,
) -> crate::JsResult<f64> {
    crate::top_scope!(__scope, globalObject);
    let __r = unsafe {
        raw::Bun__gregorianDateTimeToMS(
            core::ptr::from_ref(globalObject).cast_mut(),
            year,
            month,
            day,
            hour,
            minute,
            second,
            millisecond,
            localTime,
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__msToGregorianDateTime(
    globalObject: &crate::JSGlobalObject,
    ms: f64,
    localTime: bool,
    year: &mut core::ffi::c_int,
    month: &mut core::ffi::c_int,
    day: &mut core::ffi::c_int,
    hour: &mut core::ffi::c_int,
    minute: &mut core::ffi::c_int,
    second: &mut core::ffi::c_int,
    weekday: &mut core::ffi::c_int,
) {
    unsafe {
        raw::Bun__msToGregorianDateTime(
            core::ptr::from_ref(globalObject).cast_mut(),
            ms,
            localTime,
            year,
            month,
            day,
            hour,
            minute,
            second,
            weekday,
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__resolveTimeZoneID(name: &[u8]) -> u32 {
    unsafe { raw::Bun__resolveTimeZoneID(name.as_ptr().cast(), name.len()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__localTimeZoneID(globalObject: &crate::JSGlobalObject) -> u32 {
    unsafe { raw::Bun__localTimeZoneID(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__processTimeZoneID() -> u32 {
    unsafe { raw::Bun__processTimeZoneID() }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__utcOffsetNanosecondsInZone(ms: i64, tzID: u32) -> i64 {
    unsafe { raw::Bun__utcOffsetNanosecondsInZone(ms, tzID) }
}
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::Bun__msToGregorianDateTimeInZone;
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__gregorianDateTimeToMSInZone(
    globalObject: &crate::JSGlobalObject,
    year: core::ffi::c_int,
    month: core::ffi::c_int,
    day: core::ffi::c_int,
    hour: core::ffi::c_int,
    minute: core::ffi::c_int,
    second: core::ffi::c_int,
    millisecond: core::ffi::c_int,
    tzID: u32,
) -> f64 {
    unsafe {
        raw::Bun__gregorianDateTimeToMSInZone(
            core::ptr::from_ref(globalObject).cast_mut(),
            year,
            month,
            day,
            hour,
            minute,
            second,
            millisecond,
            tzID,
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__Temporal__fromDateTimeLiteral(
    globalObject: &crate::JSGlobalObject,
    text: &[u8],
    kind: u8,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v = unsafe {
        raw::Bun__Temporal__fromDateTimeLiteral(
            core::ptr::from_ref(globalObject).cast_mut(),
            text.as_ptr().cast(),
            text.len(),
            kind,
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__JSValue__temporalType(encodedValue: crate::JSValue) -> crate::TemporalType {
    unsafe { raw::Bun__JSValue__temporalType(encodedValue) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub unsafe fn Bun__Temporal__toTOMLDateTime(
    globalObject: &crate::JSGlobalObject,
    encodedValue: crate::JSValue,
    temporalType: crate::TemporalType,
    buf: *mut u8,
    bufLen: usize,
) -> crate::JsResult<i32> {
    crate::top_scope!(__scope, globalObject);
    let __r = unsafe {
        raw::Bun__Temporal__toTOMLDateTime(
            core::ptr::from_ref(globalObject).cast_mut(),
            encodedValue,
            temporalType,
            buf,
            bufLen,
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSMap__create(arg0: &crate::JSGlobalObject) -> crate::JSValue {
    unsafe { raw::JSC__JSMap__create(core::ptr::from_ref(arg0).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSMap__get(
    map: &crate::JSMap,
    arg1: &crate::JSGlobalObject,
    JSValue2: crate::JSValue,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, arg1);
    let __v = unsafe {
        raw::JSC__JSMap__get(
            core::ptr::from_ref(map).cast_mut(),
            core::ptr::from_ref(arg1).cast_mut(),
            JSValue2,
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(arg1))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSMap__has(
    map: &crate::JSMap,
    arg1: &crate::JSGlobalObject,
    JSValue2: crate::JSValue,
) -> crate::JsResult<bool> {
    crate::top_scope!(__scope, arg1);
    let __r = unsafe {
        raw::JSC__JSMap__has(
            core::ptr::from_ref(map).cast_mut(),
            core::ptr::from_ref(arg1).cast_mut(),
            JSValue2,
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSMap__remove(
    map: &crate::JSMap,
    arg1: &crate::JSGlobalObject,
    JSValue2: crate::JSValue,
) -> crate::JsResult<bool> {
    crate::top_scope!(__scope, arg1);
    let __r = unsafe {
        raw::JSC__JSMap__remove(
            core::ptr::from_ref(map).cast_mut(),
            core::ptr::from_ref(arg1).cast_mut(),
            JSValue2,
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSMap__clear(map: &crate::JSMap, arg1: &crate::JSGlobalObject) -> crate::JsResult<()> {
    crate::top_scope!(__scope, arg1);
    let __r = unsafe {
        raw::JSC__JSMap__clear(
            core::ptr::from_ref(map).cast_mut(),
            core::ptr::from_ref(arg1).cast_mut(),
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSMap__set(
    map: &crate::JSMap,
    arg1: &crate::JSGlobalObject,
    JSValue2: crate::JSValue,
    JSValue3: crate::JSValue,
) -> crate::JsResult<()> {
    crate::top_scope!(__scope, arg1);
    let __r = unsafe {
        raw::JSC__JSMap__set(
            core::ptr::from_ref(map).cast_mut(),
            core::ptr::from_ref(arg1).cast_mut(),
            JSValue2,
            JSValue3,
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSMap__size(map: &crate::JSMap) -> u32 {
    unsafe { raw::JSC__JSMap__size(core::ptr::from_ref(map).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__CustomGetterSetter__isGetterNull(gettersetter: &crate::CustomGetterSetter) -> bool {
    unsafe {
        raw::JSC__CustomGetterSetter__isGetterNull(core::ptr::from_ref(gettersetter).cast_mut())
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__CustomGetterSetter__isSetterNull(gettersetter: &crate::CustomGetterSetter) -> bool {
    unsafe {
        raw::JSC__CustomGetterSetter__isSetterNull(core::ptr::from_ref(gettersetter).cast_mut())
    }
}
#[allow(dead_code, unreachable_pub, unused)]
pub use self::raw::JSC__SourceProvider__deref;
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__RETURN_IF_EXCEPTION(globalObject: &crate::JSGlobalObject) -> bool {
    unsafe { raw::Bun__RETURN_IF_EXCEPTION(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub unsafe fn Bun__JSValue__bind(
    functionToBindEncoded: crate::JSValue,
    globalObject: &crate::JSGlobalObject,
    bindThisArgEncoded: crate::JSValue,
    name: *const bun_core::String,
    length: f64,
    args: *mut crate::JSValue,
    args_len: usize,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v = unsafe {
        raw::Bun__JSValue__bind(
            functionToBindEncoded,
            core::ptr::from_ref(globalObject).cast_mut(),
            bindThisArgEncoded,
            name,
            length,
            args,
            args_len,
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__JSBoundFunction__boundThis(value: crate::JSValue) -> crate::JSValue {
    unsafe { raw::Bun__JSBoundFunction__boundThis(value) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__JSValue__setPrototypeDirect(
    valueEncoded: crate::JSValue,
    prototypeEncoded: crate::JSValue,
    globalObject: &crate::JSGlobalObject,
) -> crate::JsResult<()> {
    crate::top_scope!(__scope, globalObject);
    let __r = unsafe {
        raw::Bun__JSValue__setPrototypeDirect(
            valueEncoded,
            prototypeEncoded,
            core::ptr::from_ref(globalObject).cast_mut(),
        )
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn JSC__JSGlobalObject__getCallerLineNumber(
    globalObject: &crate::JSGlobalObject,
) -> core::ffi::c_uint {
    unsafe {
        raw::JSC__JSGlobalObject__getCallerLineNumber(core::ptr::from_ref(globalObject).cast_mut())
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__REPL__evaluate(
    globalObject: &crate::JSGlobalObject,
    sourcePtr: &[u8],
    filenamePtr: &[u8],
    exception: &mut crate::JSValue,
) -> crate::JSValue {
    unsafe {
        raw::Bun__REPL__evaluate(
            core::ptr::from_ref(globalObject).cast_mut(),
            sourcePtr.as_ptr().cast(),
            sourcePtr.len(),
            filenamePtr.as_ptr().cast(),
            filenamePtr.len(),
            exception,
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__REPL__getCompletions(
    globalObject: &crate::JSGlobalObject,
    targetValue: crate::JSValue,
    prefixPtr: &[u8],
) -> crate::JSValue {
    unsafe {
        raw::Bun__REPL__getCompletions(
            core::ptr::from_ref(globalObject).cast_mut(),
            targetValue,
            prefixPtr.as_ptr().cast(),
            prefixPtr.len(),
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__REPL__getProperty(
    globalObject: &crate::JSGlobalObject,
    baseValue: crate::JSValue,
    namePtr: &[u8],
) -> crate::JSValue {
    unsafe {
        raw::Bun__REPL__getProperty(
            core::ptr::from_ref(globalObject).cast_mut(),
            baseValue,
            namePtr.as_ptr().cast(),
            namePtr.len(),
        )
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__ramSize() -> usize {
    unsafe { raw::Bun__ramSize() }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__FakeTimers__createFunction(
    globalObject: &crate::JSGlobalObject,
    function: u8,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v = unsafe {
        raw::Bun__FakeTimers__createFunction(core::ptr::from_ref(globalObject).cast_mut(), function)
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__FakeTimers__createPerformance(
    globalObject: &crate::JSGlobalObject,
    original: crate::JSValue,
    timeOrigin: f64,
) -> crate::JsResult<crate::JSValue> {
    crate::validation_scope!(__scope, globalObject);
    let __v = unsafe {
        raw::Bun__FakeTimers__createPerformance(
            core::ptr::from_ref(globalObject).cast_mut(),
            original,
            timeOrigin,
        )
    };
    __scope.assert_exception_presence_matches(__v == crate::JSValue::ZERO);
    if __v == crate::JSValue::ZERO {
        Err(crate::top_exception_scope::thrown(globalObject))
    } else {
        Ok(__v)
    }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__FakeTimers__loadNodeTimers(
    globalObject: &crate::JSGlobalObject,
) -> crate::JsResult<()> {
    crate::top_scope!(__scope, globalObject);
    let __r = unsafe {
        raw::Bun__FakeTimers__loadNodeTimers(core::ptr::from_ref(globalObject).cast_mut())
    };
    __scope.return_if_exception()?;
    Ok(__r)
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__FakeTimers__processObject(globalObject: &crate::JSGlobalObject) -> crate::JSValue {
    unsafe { raw::Bun__FakeTimers__processObject(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__FakeTimers__dateConstructor(globalObject: &crate::JSGlobalObject) -> crate::JSValue {
    unsafe { raw::Bun__FakeTimers__dateConstructor(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__FakeTimers__overriddenDateNow(globalObject: &crate::JSGlobalObject) -> f64 {
    unsafe { raw::Bun__FakeTimers__overriddenDateNow(core::ptr::from_ref(globalObject).cast_mut()) }
}
#[allow(dead_code, unreachable_pub, unused)]
#[inline]
pub fn Bun__FakeTimers__postStep(globalObject: &crate::JSGlobalObject, id: u32) {
    unsafe { raw::Bun__FakeTimers__postStep(core::ptr::from_ref(globalObject).cast_mut(), id) }
}

/// Which function in C is which intrinsic: Intrinsic_forFunction(). In the unit of the engine, because the functions of the library have no name outside of it. The names are those of intrinsics.tsv,
/// function and magic those of the tables of the library; a table that changes does not find its row here, and tests/jsc/thunks/ says so.
#include "thunks.h"

static JSValue library_mapStorage(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv), library_mapIterationNext(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv), library_mapIterationEntry(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv), library_mapIterationEntryKey(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv), library_mapIterationEntryValue(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv), library_setStorage(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv), library_setIterationNext(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv), library_setIterationEntry(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv), library_setIterationEntryKey(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv);
#define FOR_EACH_INTRINSIC_FUNCTION(R) \
    R(JSMapStorageIntrinsic, library_mapStorage, 0) R(JSMapIterationNextIntrinsic, library_mapIterationNext, 0) R(JSMapIterationEntryIntrinsic, library_mapIterationEntry, 0) R(JSMapIterationEntryKeyIntrinsic, library_mapIterationEntryKey, 0) R(JSMapIterationEntryValueIntrinsic, library_mapIterationEntryValue, 0) R(JSSetStorageIntrinsic, library_setStorage, 0) R(JSSetIterationNextIntrinsic, library_setIterationNext, 0) R(JSSetIterationEntryIntrinsic, library_setIterationEntry, 0) R(JSSetIterationEntryKeyIntrinsic, library_setIterationEntryKey, 0) \
    R(AbsIntrinsic, js_math_fabs, 0) R(SignIntrinsic, js_math_sign, 0) R(ACosIntrinsic, js_math_acos, 0) R(ASinIntrinsic, js_math_asin, 0) R(ATanIntrinsic, js_math_atan, 0) \
    R(ACoshIntrinsic, js_math_acosh, 0) R(ASinhIntrinsic, js_math_asinh, 0) R(ATanhIntrinsic, js_math_atanh, 0) R(MinIntrinsic, js_math_min_max, 0) R(MaxIntrinsic, js_math_min_max, 1) \
    R(SqrtIntrinsic, js_math_sqrt, 0) R(SinIntrinsic, js_math_sin, 0) R(CbrtIntrinsic, js_math_cbrt, 0) R(Clz32Intrinsic, js_math_clz32, 0) R(CosIntrinsic, js_math_cos, 0) \
    R(TanIntrinsic, js_math_tan, 0) R(CoshIntrinsic, js_math_cosh, 0) R(SinhIntrinsic, js_math_sinh, 0) R(TanhIntrinsic, js_math_tanh, 0) R(ArrayPushIntrinsic, js_array_push, 0) \
    R(ArrayPopIntrinsic, js_array_pop, 0) R(ArrayShiftIntrinsic, js_array_pop, 1) R(ArrayUnshiftIntrinsic, js_array_push, 1) R(ArrayConcatIntrinsic, js_array_concat, 0) \
    R(ArraySliceIntrinsic, js_array_slice, 0) R(ArraySpliceIntrinsic, js_array_slice, 1) R(ArrayIncludesIntrinsic, js_array_includes, 0) R(ArrayIndexOfIntrinsic, js_array_indexOf, 0) \
    R(ArrayConstructorOfIntrinsic, js_array_of, 0) R(JSStringIteratorIntrinsic, js_create_array_iterator, JS_ITERATOR_KIND_VALUE | 4) R(ArrayJoinIntrinsic, js_array_join, 0) R(ArraySortIntrinsic, js_array_sort, 0) R(ArrayValuesIntrinsic, js_create_array_iterator, JS_ITERATOR_KIND_VALUE) \
    R(ArrayKeysIntrinsic, js_create_array_iterator, JS_ITERATOR_KIND_KEY) R(ArrayEntriesIntrinsic, js_create_array_iterator, JS_ITERATOR_KIND_KEY_AND_VALUE) \
    R(ArrayIsArrayIntrinsic, js_array_isArray, 0) R(CharCodeAtIntrinsic, js_string_charCodeAt, 0) R(CharAtIntrinsic, js_string_charAt, 0) R(DateNowIntrinsic, js_Date_now, 0) \
    R(DatePrototypeGetTimeIntrinsic, js_date_getTime, 0) R(DatePrototypeGetFullYearIntrinsic, get_date_field, 0x01) R(DatePrototypeGetUTCFullYearIntrinsic, get_date_field, 0x00) \
    R(DatePrototypeGetMonthIntrinsic, get_date_field, 0x11) R(DatePrototypeGetUTCMonthIntrinsic, get_date_field, 0x10) R(DatePrototypeGetDateIntrinsic, get_date_field, 0x21) \
    R(DatePrototypeGetUTCDateIntrinsic, get_date_field, 0x20) R(DatePrototypeGetDayIntrinsic, get_date_field, 0x71) R(DatePrototypeGetUTCDayIntrinsic, get_date_field, 0x70) \
    R(DatePrototypeGetHoursIntrinsic, get_date_field, 0x31) R(DatePrototypeGetUTCHoursIntrinsic, get_date_field, 0x30) R(DatePrototypeGetMinutesIntrinsic, get_date_field, 0x41) \
    R(DatePrototypeGetUTCMinutesIntrinsic, get_date_field, 0x40) R(DatePrototypeGetSecondsIntrinsic, get_date_field, 0x51) R(DatePrototypeGetUTCSecondsIntrinsic, get_date_field, 0x50) \
    R(DatePrototypeGetMillisecondsIntrinsic, get_date_field, 0x61) R(DatePrototypeGetUTCMillisecondsIntrinsic, get_date_field, 0x60) \
    R(DatePrototypeGetTimezoneOffsetIntrinsic, js_date_getTimezoneOffset, 0) R(DatePrototypeGetYearIntrinsic, get_date_field, 0x101) R(DatePrototypeSetTimeIntrinsic, js_date_setTime, 0) \
    R(ErrorIsErrorIntrinsic, js_error_isError, 0) R(FromCharCodeIntrinsic, js_string_fromCharCode, 0) R(FromCodePointIntrinsic, js_string_fromCodePoint, 0) \
    R(GlobalIsFiniteIntrinsic, js_global_isFinite, 0) R(GlobalIsNaNIntrinsic, js_global_isNaN, 0) R(PowIntrinsic, js_math_pow, 0) R(FloorIntrinsic, js_math_floor, 0) \
    R(CeilIntrinsic, js_math_ceil, 0) R(RoundIntrinsic, js_math_round, 0) R(ExpIntrinsic, js_math_exp, 0) R(Expm1Intrinsic, js_math_expm1, 0) R(LogIntrinsic, js_math_log, 0) \
    R(Log10Intrinsic, js_math_log10, 0) R(Log1pIntrinsic, js_math_log1p, 0) R(Log2Intrinsic, js_math_log2, 0) R(RegExpExecIntrinsic, js_regexp_exec, 0) R(RegExpTestIntrinsic, js_regexp_test, 0) \
    R(RegExpMatchIntrinsic, js_regexp_Symbol_match, 0) R(RegExpSearchIntrinsic, js_regexp_Symbol_search, 0) R(RegExpSplitIntrinsic, js_regexp_Symbol_split, 0) \
    R(ObjectAssignIntrinsic, js_object_assign, 0) R(ObjectCreateIntrinsic, js_object_create, 0) R(ObjectDefinePropertyIntrinsic, js_object_defineProperty, 0) \
    R(ObjectGetOwnPropertyNamesIntrinsic, js_object_getOwnPropertyNames, 0) R(ObjectGetOwnPropertySymbolsIntrinsic, js_object_getOwnPropertySymbols, 0) \
    R(ObjectGetPrototypeOfIntrinsic, js_object_getPrototypeOf, 0) R(ObjectHasOwnIntrinsic, js_object_hasOwn, 0) R(ObjectIsIntrinsic, js_object_is, 0) \
    R(ObjectKeysIntrinsic, js_object_keys, JS_ITERATOR_KIND_KEY) R(ObjectToStringIntrinsic, js_object_toString, 0) R(ReflectGetPrototypeOfIntrinsic, js_object_getPrototypeOf, 1) \
    R(ReflectOwnKeysIntrinsic, js_reflect_ownKeys, 0) R(StringPrototypeConcatIntrinsic, js_string_concat, 0) R(StringPrototypeAtIntrinsic, js_string_at, 0) \
    R(StringPrototypeCodePointAtIntrinsic, js_string_codePointAt, 0) R(StringPrototypeIndexOfIntrinsic, js_string_indexOf, 0) R(StringPrototypeLastIndexOfIntrinsic, js_string_indexOf, 1) \
    R(StringPrototypeIncludesIntrinsic, js_string_includes, 0) R(StringPrototypeStartsWithIntrinsic, js_string_includes, 1) R(StringPrototypeEndsWithIntrinsic, js_string_includes, 2) \
    R(StringPrototypeLocaleCompareIntrinsic, js_string_localeCompare, 0) R(StringPrototypeValueOfIntrinsic, js_string_toString, 0) \
    R(StringPrototypeMatchIntrinsic, js_string_match, JS_ATOM_Symbol_match) R(StringPrototypeSearchIntrinsic, js_string_match, JS_ATOM_Symbol_search) \
    R(StringPrototypeReplaceIntrinsic, js_string_replace, 0) R(StringPrototypeReplaceAllIntrinsic, js_string_replace, 1) R(StringPrototypeSplitIntrinsic, js_string_split, 0) \
    R(StringPrototypeSliceIntrinsic, js_string_slice, 0) R(StringPrototypeSubstringIntrinsic, js_string_substring, 0) R(StringPrototypeSubstrIntrinsic, js_string_substr, 0) \
    R(StringPrototypeToLowerCaseIntrinsic, js_string_toLowerCase, 1) R(StringPrototypeToUpperCaseIntrinsic, js_string_toLowerCase, 0) R(StringPrototypeTrimIntrinsic, js_string_trim, 3) \
    R(StringPrototypeTrimStartIntrinsic, js_string_trim, 1) R(StringPrototypeTrimEndIntrinsic, js_string_trim, 2) R(SymbolPrototypeToStringIntrinsic, js_symbol_toString, 0) \
    R(NumberPrototypeToStringIntrinsic, js_number_toString, 0) R(NumberIsFiniteIntrinsic, js_number_isFinite, 0) R(NumberIsNaNIntrinsic, js_number_isNaN, 0) \
    R(NumberIsSafeIntegerIntrinsic, js_number_isSafeInteger, 0) R(NumberIsIntegerIntrinsic, js_number_isInteger, 0) R(IMulIntrinsic, js_math_imul, 0) R(RandomIntrinsic, js_math_random, 0) \
    R(FRoundIntrinsic, js_math_fround, 0) R(F16RoundIntrinsic, js_math_f16round, 0) R(TruncIntrinsic, js_math_trunc, 0) \
    R(TypedArrayValuesIntrinsic, js_create_typed_array_iterator, JS_ITERATOR_KIND_VALUE) R(TypedArrayKeysIntrinsic, js_create_typed_array_iterator, JS_ITERATOR_KIND_KEY) \
    R(TypedArrayEntriesIntrinsic, js_create_typed_array_iterator, JS_ITERATOR_KIND_KEY_AND_VALUE) R(TypedArraySetIntrinsic, js_typed_array_set, 0) \
    R(ArrayBufferIsViewIntrinsic, js_array_buffer_isView, 0) R(JSMapGetIntrinsic, js_map_get, 0) R(JSMapHasIntrinsic, js_map_has, 0) R(JSMapSetIntrinsic, js_map_set, 0) \
    R(JSMapDeleteIntrinsic, js_map_delete, 0) R(JSMapIteratorNextIntrinsic, js_map_iterator_next, 0) R(JSSetIteratorNextIntrinsic, js_map_iterator_next, 1) \
    R(JSSetHasIntrinsic, js_map_has, 1) R(JSSetAddIntrinsic, js_map_set, MAGIC_SET) R(JSSetDeleteIntrinsic, js_map_delete, MAGIC_SET) \
    R(JSStringIteratorNextIntrinsic, js_string_iterator_next, 0) R(JSWeakMapGetIntrinsic, js_map_get, MAGIC_WEAK) R(JSWeakMapHasIntrinsic, js_map_has, MAGIC_WEAK) \
    R(JSWeakMapSetIntrinsic, js_map_set, MAGIC_WEAK) R(JSWeakSetHasIntrinsic, js_map_has, 1 | MAGIC_WEAK) R(JSWeakSetAddIntrinsic, js_map_set, MAGIC_SET | MAGIC_WEAK) \
    R(HasOwnPropertyIntrinsic, js_object_hasOwnProperty, 0) R(AtomicsAddIntrinsic, js_atomics_op, ATOMICS_OP_ADD) R(AtomicsAndIntrinsic, js_atomics_op, ATOMICS_OP_AND) \
    R(AtomicsCompareExchangeIntrinsic, js_atomics_op, ATOMICS_OP_COMPARE_EXCHANGE) R(AtomicsExchangeIntrinsic, js_atomics_op, ATOMICS_OP_EXCHANGE) \
    R(AtomicsIsLockFreeIntrinsic, js_atomics_isLockFree, 0) R(AtomicsLoadIntrinsic, js_atomics_op, ATOMICS_OP_LOAD) R(AtomicsNotifyIntrinsic, js_atomics_notify, 0) \
    R(AtomicsOrIntrinsic, js_atomics_op, ATOMICS_OP_OR) R(AtomicsPauseIntrinsic, js_atomics_pause, 0) R(AtomicsStoreIntrinsic, js_atomics_store, 0) \
    R(AtomicsSubIntrinsic, js_atomics_op, ATOMICS_OP_SUB) R(AtomicsWaitIntrinsic, js_atomics_wait, 0) R(AtomicsWaitAsyncIntrinsic, js_atomics_waitAsync, 0) \
    R(AtomicsXorIntrinsic, js_atomics_op, ATOMICS_OP_XOR) R(ParseIntIntrinsic, js_parseInt, 0) R(FunctionToStringIntrinsic, js_function_toString, 0) R(FunctionBindIntrinsic, js_function_bind, 0) \
    R(RegExpStringIteratorNextIntrinsic, js_regexp_string_iterator_next, 0) R(PromiseConstructorResolveIntrinsic, js_promise_resolve, 0) R(PromiseConstructorRejectIntrinsic, js_promise_resolve, 1) \
    R(PromisePrototypeThenIntrinsic, js_promise_then, 0) R(PromisePrototypeCatchIntrinsic, js_promise_catch, 0) R(TypedArrayLengthIntrinsic, js_typed_array_get_length, 0) \
    R(TypedArrayByteLengthIntrinsic, js_typed_array_get_byteLength, 0) R(DataViewByteLengthIntrinsic, js_dataview_get_byteLength, 0) \
    R(TypedArrayByteOffsetIntrinsic, js_typed_array_get_byteOffset, 0) R(TypedArrayBufferIntrinsic, js_typed_array_get_buffer, 0) R(UnderscoreProtoIntrinsic, js_object_get___proto__, 0) \
    R(JSSetSizeIntrinsic, js_map_get_size, 1) R(JSMapSizeIntrinsic, js_map_get_size, 0) R(RegExpHasIndicesIntrinsic, js_regexp_get_flag, LRE_FLAG_INDICES) \
    R(RegExpGlobalIntrinsic, js_regexp_get_flag, LRE_FLAG_GLOBAL) R(RegExpIgnoreCaseIntrinsic, js_regexp_get_flag, LRE_FLAG_IGNORECASE) \
    R(RegExpMultilineIntrinsic, js_regexp_get_flag, LRE_FLAG_MULTILINE) R(RegExpDotAllIntrinsic, js_regexp_get_flag, LRE_FLAG_DOTALL) \
    R(RegExpUnicodeIntrinsic, js_regexp_get_flag, LRE_FLAG_UNICODE) R(RegExpUnicodeSetsIntrinsic, js_regexp_get_flag, LRE_FLAG_UNICODE_SETS) \
    R(RegExpStickyIntrinsic, js_regexp_get_flag, LRE_FLAG_STICKY) R(DataViewGetInt8, js_dataview_getValue, JS_CLASS_INT8_ARRAY) R(DataViewGetUint8, js_dataview_getValue, JS_CLASS_UINT8_ARRAY) \
    R(DataViewGetInt16, js_dataview_getValue, JS_CLASS_INT16_ARRAY) R(DataViewGetUint16, js_dataview_getValue, JS_CLASS_UINT16_ARRAY) \
    R(DataViewGetInt32, js_dataview_getValue, JS_CLASS_INT32_ARRAY) R(DataViewGetUint32, js_dataview_getValue, JS_CLASS_UINT32_ARRAY) \
    R(DataViewGetFloat16, js_dataview_getValue, JS_CLASS_FLOAT16_ARRAY) R(DataViewGetFloat32, js_dataview_getValue, JS_CLASS_FLOAT32_ARRAY) \
    R(DataViewGetFloat64, js_dataview_getValue, JS_CLASS_FLOAT64_ARRAY) R(DataViewGetBigInt64, js_dataview_getValue, JS_CLASS_BIG_INT64_ARRAY) \
    R(DataViewGetBigUint64, js_dataview_getValue, JS_CLASS_BIG_UINT64_ARRAY) R(DataViewSetInt8, js_dataview_setValue, JS_CLASS_INT8_ARRAY) \
    R(DataViewSetUint8, js_dataview_setValue, JS_CLASS_UINT8_ARRAY) R(DataViewSetInt16, js_dataview_setValue, JS_CLASS_INT16_ARRAY) \
    R(DataViewSetUint16, js_dataview_setValue, JS_CLASS_UINT16_ARRAY) R(DataViewSetInt32, js_dataview_setValue, JS_CLASS_INT32_ARRAY) \
    R(DataViewSetUint32, js_dataview_setValue, JS_CLASS_UINT32_ARRAY) R(DataViewSetFloat16, js_dataview_setValue, JS_CLASS_FLOAT16_ARRAY) \
    R(DataViewSetFloat32, js_dataview_setValue, JS_CLASS_FLOAT32_ARRAY) R(DataViewSetFloat64, js_dataview_setValue, JS_CLASS_FLOAT64_ARRAY) \
    R(DataViewSetBigInt64, js_dataview_setValue, JS_CLASS_BIG_INT64_ARRAY) R(DataViewSetBigUint64, js_dataview_setValue, JS_CLASS_BIG_UINT64_ARRAY) \
    R(BooleanConstructorIntrinsic, js_boolean_constructor, 0) R(StringConstructorIntrinsic, js_string_constructor, 0) R(NumberConstructorIntrinsic, js_number_constructor, 0) \
    R(SpeciesGetterIntrinsic, js_get_this, 0) R(JSMapKeysIntrinsic, js_create_map_iterator, (JS_ITERATOR_KIND_KEY << 2) | 0) \
    R(JSMapValuesIntrinsic, js_create_map_iterator, (JS_ITERATOR_KIND_VALUE << 2) | 0) R(JSMapEntriesIntrinsic, js_create_map_iterator, (JS_ITERATOR_KIND_KEY_AND_VALUE << 2) | 0) \
    R(JSSetValuesIntrinsic, js_create_map_iterator, (JS_ITERATOR_KIND_KEY << 2) | 1) R(JSSetEntriesIntrinsic, js_create_map_iterator, (JS_ITERATOR_KIND_KEY_AND_VALUE << 2) | 1)

typedef struct IntrinsicFunction { const void *function; int16_t magic; uint8_t intrinsic; } IntrinsicFunction;
static const IntrinsicFunction intrinsicFunctions[] = {
#define R(intrinsic, function, magic) { (const void *)function, magic, intrinsic },
    FOR_EACH_INTRINSIC_FUNCTION(R)
#undef R
};
/// Open addressing, 0 is an empty place, otherwise the row and one. Made once for the process: addresses are not known when it is compiled.
static uint8_t intrinsicSlots[512];
static js_once_t intrinsicSlotsOnce = JS_ONCE_INIT;
_Static_assert(countof(intrinsicFunctions) < 255, "a row fits into a byte");
static uint32_t intrinsicSlotOf(const void *function, int magic)
{
    uint64_t bits = ((uintptr_t)function + (uint64_t)(uint16_t)magic * 0x10001) * UINT64_C(0x9e3779b97f4a7c15);
    return (uint32_t)(bits >> 55);
}
static void makeIntrinsicSlots(void)
{
    for (size_t i = 0; i < countof(intrinsicFunctions); i++) {
        uint32_t slot = intrinsicSlotOf(intrinsicFunctions[i].function, intrinsicFunctions[i].magic);
        while (intrinsicSlots[slot])
            slot = (slot + 1) % countof(intrinsicSlots);
        intrinsicSlots[slot] = (uint8_t)(i + 1);
    }
}
Intrinsic Intrinsic_forFunction(const void *function, int magic, JSAtom name)
{
    if (function == (const void *)js_iterator_proto_iterator && !magic) {
        if (name == JS_ATOM_Symbol_asyncIterator)
            return AsyncIteratorIntrinsic;
        return name == JS_ATOM_Symbol_iterator ? IteratorIntrinsic : NoIntrinsic;
    }
    js_once(&intrinsicSlotsOnce, makeIntrinsicSlots);
    for (uint32_t slot = intrinsicSlotOf(function, magic); intrinsicSlots[slot]; slot = (slot + 1) % countof(intrinsicSlots)) {
        const IntrinsicFunction *row = &intrinsicFunctions[intrinsicSlots[slot] - 1];
        if (row->function == function && row->magic == (int16_t)magic)
            return (Intrinsic)row->intrinsic;
    }
    return NoIntrinsic;
}

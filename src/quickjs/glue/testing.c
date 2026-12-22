/// What `bun:internal-for-testing` makes when Bun's own tests load it: the counterparts of
/// src/jsc/bindings/JSCTestingHelpers.cpp, NoOpForTesting.cpp and of the functions for tests in CallSite.cpp and
/// IsolatedModuleCache.cpp.

typedef struct TestingFunction {
    const char *name;
    int length;
    LkHostFunction *function;
} TestingFunction;

static LkValue testing_argument(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? frame->argv[index] : LK_UNDEFINED;
}

/// Whether the text of the first argument is stored with 16 bits per unit. LK_EMPTY: it is no string.
static LkValue testing_is_wide(JSContext *ctx, const LkCallFrame *frame, bool expected)
{
    LkStringView view;
    if (!JS_IsString(lk_decode(testing_argument(frame, 0)))) {
        JS_ThrowTypeError(ctx, "Expected a string");
        return LK_EMPTY;
    }
    if (!lk_view(ctx, lk_decode(frame->argv[0]), &view))
        return LK_EMPTY;
    return lk_bool(view.is_16_bit == expected);
}

static LkValue testing_is_utf16(JSContext *ctx, LkCallFrame *frame)
{
    return testing_is_wide(ctx, frame, true);
}

static LkValue testing_is_latin1(JSContext *ctx, LkCallFrame *frame)
{
    return testing_is_wide(ctx, frame, false);
}

/// The bits of an object, as a BigInt that does not keep it alive.
static LkValue testing_raw_address(JSContext *ctx, LkCallFrame *frame)
{
    LkValue value = testing_argument(frame, 0);
    return lk_is_heap(value) ? lk_own(ctx, JS_NewBigUint64(ctx, value)) : LK_UNDEFINED;
}

/// Whether an object with those bits is alive. Reads only the list of the objects, never the address itself. The engine has no
/// list of strings, symbols and BigInts: false for those. It frees an object at once, so a new one can have the same address.
static LkValue testing_is_live(JSContext *ctx, LkCallFrame *frame)
{
    int64_t bits;
    if (JS_ToBigInt64(ctx, &bits, lk_decode(testing_argument(frame, 0))) < 0)
        return LK_EMPTY;
    struct list_head *el;
    list_for_each(el, &ctx->rt->gc_obj_list) {
        JSGCObjectHeader *header = list_entry(el, JSGCObjectHeader, link);
        if ((uintptr_t)header == (uintptr_t)bits)
            return lk_bool(JS_GC_TYPE(header) == JS_GC_OBJ_TYPE_JS_OBJECT && JS_REF_COUNT(header) > 0);
    }
    return LK_FALSE;
}

static LkValue testing_collect(JSContext *ctx, LkCallFrame *frame)
{
    JS_RunGC(ctx->rt);
    return LK_UNDEFINED;
}

/// This engine only interprets, which JavaScriptCore calls "LLInt". `undefined` for what is no function of the program.
static LkValue testing_tier(JSContext *ctx, LkCallFrame *frame)
{
    return JS_GetFunctionBytecode(lk_decode(testing_argument(frame, 0))) ? lk_own(ctx, JS_NewString(ctx, "LLInt")) : LK_UNDEFINED;
}

static LkValue testing_object(JSContext *ctx, JSValueConst prototype, const TestingFunction *functions, size_t count, int flags)
{
    LkValue object = lk_own(ctx, JS_NewObjectProto(ctx, prototype));
    for (size_t i = 0; i < count && object != LK_EMPTY; i++) {
        JSValue function = lk_new_host_function(ctx, functions[i].name, functions[i].length, functions[i].function, false);
        if (JS_IsException(function) || JS_DefinePropertyValueStr(ctx, lk_decode(object), functions[i].name, function, flags) < 0)
            return LK_EMPTY;
    }
    return object;
}

LkValue createJSCTestingHelpers(JSContext *ctx)
{
    static const TestingFunction functions[] = {
        { "isUTF16String", 1, testing_is_utf16 },
        { "isLatin1String", 1, testing_is_latin1 },
        { "rawCellAddress", 1, testing_raw_address },
        { "collectSyncWithoutSweep", 0, testing_collect },
        { "isLiveCellAtRawAddress", 1, testing_is_live },
        { "jitTierOf", 1, testing_tier },
    };
    return testing_object(ctx, ctx->class_proto[JS_CLASS_OBJECT], functions, countof(functions), JS_PROP_ENUMERABLE | JS_PROP_WRITABLE);
}

static LkValue testing_no_op(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

static LkValue testing_callback(JSContext *ctx, LkCallFrame *frame)
{
    return lk_call(ctx, testing_argument(frame, 0), LK_UNDEFINED, 0, NULL);
}

/// Functions and an accessor that do nothing, to measure how long a call takes. In JavaScriptCore the accessor is a native one,
/// which `Object.getOwnPropertyDescriptor` shows as a property with the value `undefined`.
LkValue createNoOpForTesting(JSContext *ctx)
{
    static const TestingFunction functions[] = {
        { "function", 0, testing_no_op },
        { "callback", 0, testing_callback },
    };
    LkValue object = testing_object(ctx, JS_NULL, functions, countof(functions), JS_PROP_C_W_E);
    LkValue getter = lk_own(ctx, lk_new_host_function(ctx, "getterSetter", 0, testing_no_op, false));
    if (object == LK_EMPTY || getter == LK_EMPTY)
        return LK_EMPTY;
    JSAtom name = JS_NewAtom(ctx, "getterSetter");
    if (name == JS_ATOM_NULL)
        return LK_EMPTY;
    int defined = JS_DefinePropertyGetSet(ctx, lk_decode(object), name, lk_dup(getter), lk_dup(getter), JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    JS_FreeAtom(ctx, name);
    return defined < 0 ? LK_EMPTY : object;
}

static LkValue testing_native_frame(JSContext *ctx, LkCallFrame *frame)
{
    LkValue callback = testing_argument(frame, 0);
    if (JS_IsFunction(ctx, lk_decode(callback)))
        return lk_call(ctx, callback, LK_UNDEFINED, 0, NULL);
    JS_ThrowTypeError(ctx, "nativeFrameForTesting needs a function to call");
    return LK_EMPTY;
}

/// Calls its argument, so that a native frame is in the stack.
LkValue createNativeFrameForTesting(JSContext *ctx)
{
    return lk_own(ctx, lk_new_host_function(ctx, "nativeFrameForTesting", 1, testing_native_frame, false));
}

static LkValue testing_source_type(JSContext *ctx, LkCallFrame *frame)
{
    JSValue key = JS_ToString(ctx, lk_decode(testing_argument(frame, 0)));
    JS_FreeValue(ctx, key);
    return JS_IsException(key) ? LK_EMPTY : LK_NULL;
}

/// `bun test --isolate` keeps the parsed files of JavaScriptCore for the next realm. There is no such cache for this engine, so
/// no file is ever in it.
LkValue createIsolatedModuleCacheSourceTypeForTesting(JSContext *ctx)
{
    return lk_own(ctx, lk_new_host_function(ctx, "isolatedModuleCacheSourceType", 1, testing_source_type, false));
}

/// Whether this build has the address sanitizer.
LkValue jsFunction_isASANEnabled(JSContext *ctx, LkCallFrame *frame)
{
#if defined(__SANITIZE_ADDRESS__)
    return LK_TRUE;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
    return LK_TRUE;
#else
    return LK_FALSE;
#endif
#else
    return LK_FALSE;
#endif
}

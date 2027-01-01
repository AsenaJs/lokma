/// The C++ interface of V8 for addons, beyond what Bun has: the kinds of values, conversions, `BigInt`, `Symbol`, `Date`,
/// `RegExp`, `JSON`, boxed primitives, the rest of `String`.

#include "v8.h"

#include <math.h>

extern const char *Bun__reported_node_v8_version;

JSValue json_stringify(JSContext *ctx, JSValueConst value, JSValueConst replacer, JSValueConst space);

#define V8_KIND(symbol, class_id)                      \
    V8_EXPORT bool _ZNK2v85Value##symbol(V8Local this) \
    {                                                  \
        return v8_is_class(this, class_id);            \
    }

/// `v8::Value::IsSet() const` and the others that ask for one class of the engine.
V8_KIND(5IsSetEv, JS_CLASS_SET)
V8_KIND(6IsDateEv, JS_CLASS_DATE)
V8_KIND(8IsRegExpEv, JS_CLASS_REGEXP)
V8_KIND(9IsPromiseEv, JS_CLASS_PROMISE)
V8_KIND(9IsWeakMapEv, JS_CLASS_WEAKMAP)
V8_KIND(9IsWeakSetEv, JS_CLASS_WEAKSET)
V8_KIND(9IsWeakRefEv, JS_CLASS_WEAK_REF)
V8_KIND(7IsProxyEv, JS_CLASS_PROXY)
V8_KIND(13IsMapIteratorEv, JS_CLASS_MAP_ITERATOR)
V8_KIND(13IsSetIteratorEv, JS_CLASS_SET_ITERATOR)
V8_KIND(14IsBigIntObjectEv, JS_CLASS_BIG_INT)
V8_KIND(15IsBooleanObjectEv, JS_CLASS_BOOLEAN)
V8_KIND(14IsNumberObjectEv, JS_CLASS_NUMBER)
V8_KIND(14IsStringObjectEv, JS_CLASS_STRING)
V8_KIND(14IsSymbolObjectEv, JS_CLASS_SYMBOL)
V8_KIND(23IsModuleNamespaceObjectEv, JS_CLASS_MODULE_NS)
V8_KIND(13IsArrayBufferEv, JS_CLASS_ARRAY_BUFFER)
V8_KIND(19IsSharedArrayBufferEv, JS_CLASS_SHARED_ARRAY_BUFFER)
V8_KIND(10IsDataViewEv, JS_CLASS_DATAVIEW)
V8_KIND(19IsUint8ClampedArrayEv, JS_CLASS_UINT8C_ARRAY)
V8_KIND(11IsInt8ArrayEv, JS_CLASS_INT8_ARRAY)
V8_KIND(13IsUint16ArrayEv, JS_CLASS_UINT16_ARRAY)
V8_KIND(12IsInt16ArrayEv, JS_CLASS_INT16_ARRAY)
V8_KIND(13IsUint32ArrayEv, JS_CLASS_UINT32_ARRAY)
V8_KIND(12IsInt32ArrayEv, JS_CLASS_INT32_ARRAY)
V8_KIND(14IsFloat16ArrayEv, JS_CLASS_FLOAT16_ARRAY)
V8_KIND(14IsFloat32ArrayEv, JS_CLASS_FLOAT32_ARRAY)
V8_KIND(14IsFloat64ArrayEv, JS_CLASS_FLOAT64_ARRAY)
V8_KIND(15IsBigInt64ArrayEv, JS_CLASS_BIG_INT64_ARRAY)
V8_KIND(16IsBigUint64ArrayEv, JS_CLASS_BIG_UINT64_ARRAY)

/// `v8::Value::IsSymbol() const`.
V8_EXPORT bool _ZNK2v85Value8IsSymbolEv(V8Local this)
{
    return JS_IsSymbol(v8_get(this));
}

/// `v8::Value::IsName() const`.
V8_EXPORT bool _ZNK2v85Value6IsNameEv(V8Local this)
{
    JSValue value = v8_get(this);
    return JS_IsSymbol(value) || JS_IsString(value);
}

/// `v8::Value::IsNativeError() const`.
V8_EXPORT bool _ZNK2v85Value13IsNativeErrorEv(V8Local this)
{
    return JS_IsError(v8_get(this));
}

/// `v8::Value::IsExternal() const`.
V8_EXPORT bool _ZNK2v85Value10IsExternalEv(V8Local this)
{
    void *pointer;
    return lk_napi_external_value(v8_value(*this), &pointer);
}

/// `v8::Value::IsArgumentsObject() const`.
V8_EXPORT bool _ZNK2v85Value17IsArgumentsObjectEv(V8Local this)
{
    return v8_is_class(this, JS_CLASS_ARGUMENTS) || v8_is_class(this, JS_CLASS_MAPPED_ARGUMENTS);
}

/// `v8::Value::IsAsyncFunction() const`: also an async generator.
V8_EXPORT bool _ZNK2v85Value15IsAsyncFunctionEv(V8Local this)
{
    return v8_is_class(this, JS_CLASS_ASYNC_FUNCTION) || v8_is_class(this, JS_CLASS_ASYNC_GENERATOR_FUNCTION);
}

/// `v8::Value::IsGeneratorFunction() const`: also an async one.
V8_EXPORT bool _ZNK2v85Value19IsGeneratorFunctionEv(V8Local this)
{
    return v8_is_class(this, JS_CLASS_GENERATOR_FUNCTION) || v8_is_class(this, JS_CLASS_ASYNC_GENERATOR_FUNCTION);
}

/// `v8::Value::IsGeneratorObject() const`: also an async one.
V8_EXPORT bool _ZNK2v85Value17IsGeneratorObjectEv(V8Local this)
{
    return v8_is_class(this, JS_CLASS_GENERATOR) || v8_is_class(this, JS_CLASS_ASYNC_GENERATOR);
}

/// `v8::Value::TypeOf(v8::Isolate*)`.
V8_EXPORT V8Local _ZN2v85Value6TypeOfEPNS_7IsolateE(V8Local this, V8Isolate *isolate)
{
    JSContext *ctx = v8_realm(isolate);
    return v8_local(isolate, JS_AtomToString(ctx, js_operator_typeof(ctx, v8_get(this))));
}

/// `v8::Value::BooleanValue(v8::Isolate*) const`.
V8_EXPORT bool _ZNK2v85Value12BooleanValueEPNS_7IsolateE(V8Local this, V8Isolate *isolate)
{
    return JS_ToBool(v8_realm(isolate), v8_get(this)) > 0;
}

/// `v8::Value::ToBoolean(v8::Isolate*) const`.
V8_EXPORT V8Local _ZNK2v85Value9ToBooleanEPNS_7IsolateE(V8Local this, V8Isolate *isolate)
{
    return v8_local(isolate, js_bool(_ZNK2v85Value12BooleanValueEPNS_7IsolateE(this, isolate)));
}

/// False with an exception that a `v8::TryCatch` may have taken.
static bool v8_to_number(V8Local this, V8Local context, double *number)
{
    JSContext *ctx = v8_context_of(context);
    if (JS_ToFloat64(ctx, number, v8_get(this)) >= 0)
        return true;
    v8_failed(v8_isolate_of(ctx));
    return false;
}

/// `v8::Value::NumberValue(v8::Local<v8::Context>) const`.
V8_EXPORT V8MaybeDouble _ZNK2v85Value11NumberValueENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    double number;
    return v8_to_number(this, context, &number) ? (V8MaybeDouble){ true, number } : (V8MaybeDouble){ 0 };
}

/// `v8::Value::ToNumber(v8::Local<v8::Context>) const`.
V8_EXPORT V8Local _ZNK2v85Value8ToNumberENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    double number;
    return v8_to_number(this, context, &number) ? v8_local(v8_isolate_of(ctx), JS_NewNumber(ctx, number)) : NULL;
}

/// `v8::Value::IntegerValue(v8::Local<v8::Context>) const`: a number that is too large becomes the nearest limit.
V8_EXPORT V8MaybeInt64 _ZNK2v85Value12IntegerValueENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    double number;
    if (!v8_to_number(this, context, &number))
        return (V8MaybeInt64){ 0 };
    if (isnan(number))
        return (V8MaybeInt64){ true, 0 };
    return (V8MaybeInt64){ true, number >= 0x1p63 ? INT64_MAX : number < -0x1p63 ? INT64_MIN : (int64_t)number };
}

/// `v8::Value::Int32Value(v8::Local<v8::Context>) const`.
V8_EXPORT V8MaybeInt32 _ZNK2v85Value10Int32ValueENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    V8MaybeUint32 number = _ZNK2v85Value11Uint32ValueENS_5LocalINS_7ContextEEE(this, context);
    return (V8MaybeInt32){ number.has_value, (int32_t)number.value };
}

/// `v8::Value::ToUint32(v8::Local<v8::Context>) const`.
V8_EXPORT V8Local _ZNK2v85Value8ToUint32ENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    V8MaybeUint32 number = _ZNK2v85Value11Uint32ValueENS_5LocalINS_7ContextEEE(this, context);
    return number.has_value ? v8_local(v8_isolate_of(v8_context_of(context)), js_uint32(number.value)) : NULL;
}

/// `v8::Value::ToObject(v8::Local<v8::Context>) const`.
V8_EXPORT V8Local _ZNK2v85Value8ToObjectENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    return v8_local(v8_isolate_of(ctx), JS_ToObject(ctx, v8_get(this)));
}

/// `v8::Value::ToArrayIndex(v8::Local<v8::Context>) const`: empty for what is no index.
V8_EXPORT V8Local _ZNK2v85Value12ToArrayIndexENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    V8Isolate *isolate = v8_isolate_of(ctx);
    JSValue text = JS_ToString(ctx, v8_get(this));
    if (JS_IsException(text))
        return v8_local(isolate, text);
    JSAtom atom = JS_ValueToAtom(ctx, text);
    JS_FreeValue(ctx, text);
    uint32_t index;
    bool is_index = atom != JS_ATOM_NULL && JS_AtomIsArrayIndex(ctx, &index, atom);
    JS_FreeAtom(ctx, atom);
    return is_index ? v8_local(isolate, js_uint32(index)) : NULL;
}

/// `v8::Value::Equals(v8::Local<v8::Context>, v8::Local<v8::Value>) const`.
V8_EXPORT V8MaybeBool _ZNK2v85Value6EqualsENS_5LocalINS_7ContextEEENS1_IS0_EE(V8Local this, V8Local context, V8Local other)
{
    JSContext *ctx = v8_context_of(context);
    return v8_maybe(ctx, JS_IsEqual(ctx, v8_get(this), v8_get(other)));
}

/// `v8::Value::SameValue(v8::Local<v8::Value>) const`.
V8_EXPORT bool _ZNK2v85Value9SameValueENS_5LocalIS0_EE(V8Local this, V8Local other)
{
    return JS_IsSameValue(v8_realm(v8_current()), v8_get(this), v8_get(other));
}

/// `v8::BigInt::NewFromUnsigned(v8::Isolate*, unsigned long)`.
V8_EXPORT V8Local _ZN2v86BigInt15NewFromUnsignedEPNS_7IsolateEm(V8Isolate *isolate, uint64_t value)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    return v8_local(isolate, JS_NewBigUint64(ctx, value));
}

/// `v8::BigInt::NewFromWords(v8::Local<v8::Context>, int, int, unsigned long const*)`.
V8_EXPORT V8Local _ZN2v86BigInt12NewFromWordsENS_5LocalINS_7ContextEEEiiPKm(V8Local context, int sign, int count, const uint64_t *words)
{
    JSContext *ctx = v8_context_of(context);
    V8Isolate *isolate = v8_isolate_of(ctx);
    V8_UNGATED(ctx);
    uint64_t none = 0;
    napi_value result = NULL;
    napi_create_bigint_words(isolate->env, sign, count, count ? words : &none, &result);
    return v8_from_napi(isolate, result);
}

/// The lower 64 bits, and whether they say it all in the signedness of `is_signed`.
static uint64_t v8_big_int_low(V8Local this, bool *lossless, bool is_signed)
{
    JSContext *ctx = v8_realm(v8_current());
    V8_UNGATED(ctx);
    int64_t low = 0;
    JS_ToBigInt64(ctx, &low, v8_get(this));
    if (lossless) {
        JSValue same = is_signed ? JS_NewBigInt64(ctx, low) : JS_NewBigUint64(ctx, low);
        *lossless = JS_IsStrictEqual(ctx, same, v8_get(this));
        JS_FreeValue(ctx, same);
    }
    return low;
}

/// `v8::BigInt::Int64Value(bool*) const`.
V8_EXPORT int64_t _ZNK2v86BigInt10Int64ValueEPb(V8Local this, bool *lossless)
{
    return v8_big_int_low(this, lossless, true);
}

/// `v8::BigInt::Uint64Value(bool*) const`.
V8_EXPORT uint64_t _ZNK2v86BigInt11Uint64ValueEPb(V8Local this, bool *lossless)
{
    return v8_big_int_low(this, lossless, false);
}

/// `v8::BigInt::WordCount() const`.
V8_EXPORT int _ZNK2v86BigInt9WordCountEv(V8Local this)
{
    size_t count = 0;
    napi_get_value_bigint_words(v8_current()->env, v8_to_napi(this), NULL, &count, NULL);
    return count;
}

/// `v8::BigInt::ToWordsArray(int*, int*, unsigned long*) const`: `count` is the room, then the words that it takes.
V8_EXPORT void _ZNK2v86BigInt12ToWordsArrayEPiS1_Pm(V8Local this, int *sign, int *count, uint64_t *words)
{
    int ignored;
    uint64_t spare;
    size_t room = words ? *count : 0;
    napi_get_value_bigint_words(v8_current()->env, v8_to_napi(this), sign ? sign : &ignored, &room, words ? words : &spare);
    *count = room;
}

static uint32_t v8_hash(uint64_t bits)
{
    uint32_t hash = (bits * 0x9e3779b97f4a7c15ull) >> 34;
    return hash ? hash : 1;
}

/// `v8::Name::GetIdentityHash()`: that of the characters, so equal strings have the same.
V8_EXPORT int _ZN2v84Name15GetIdentityHashEv(V8Local this)
{
    if (!JS_IsString(v8_get(this)))
        return v8_hash(v8_value(*this) >> 3);
    LkStringView view = v8_view(this);
    uint64_t hash = view.length;
    for (size_t i = 0; i < view.length; i++)
        hash = (hash ^ (view.is_16_bit ? ((const uint16_t *)view.characters)[i] : ((const uint8_t *)view.characters)[i])) * 0x100000001b3ull;
    return v8_hash(hash);
}

/// `v8::Symbol::New(v8::Isolate*, v8::Local<v8::String>)`.
V8_EXPORT V8Local _ZN2v86Symbol3NewEPNS_7IsolateENS_5LocalINS_6StringEEE(V8Isolate *isolate, V8Local description)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    return v8_local(isolate, description ? napi_new_symbol(ctx, JS_DupValue(ctx, v8_get(description)), JS_ATOM_TYPE_SYMBOL)
                                         : JS_NewSymbolInternal(ctx, NULL, JS_ATOM_TYPE_SYMBOL));
}

/// `v8::Symbol::For(v8::Isolate*, v8::Local<v8::String>)`: the registry of `Symbol.for()`.
V8_EXPORT V8Local _ZN2v86Symbol3ForEPNS_7IsolateENS_5LocalINS_6StringEEE(V8Isolate *isolate, V8Local description)
{
    JSValueConst arguments[] = { v8_get(description) };
    return v8_local(isolate, js_symbol_for(v8_realm(isolate), JS_UNDEFINED, 1, arguments));
}

/// What a registry of the isolate has under a name. `type` says what is made when it has nothing.
static JSValue v8_registered(V8Isolate *isolate, JSValue *registry, V8Local name, int type)
{
    JSContext *ctx = v8_realm(isolate);
    if (JS_IsUndefined(*registry))
        *registry = JS_NewObjectProto(ctx, JS_NULL);
    JSAtom key = JS_ValueToAtom(ctx, v8_get(name));
    if (key == JS_ATOM_NULL || JS_IsException(*registry))
        v8_fatal("no memory for a v8::Symbol");
    JSValue symbol = JS_GetProperty(ctx, *registry, key);
    if (JS_IsUndefined(symbol)) {
        symbol = napi_new_symbol(ctx, JS_DupValue(ctx, v8_get(name)), type);
        if (JS_IsException(symbol) || JS_DefinePropertyValue(ctx, *registry, key, JS_DupValue(ctx, symbol), JS_PROP_C_W_E) < 0)
            v8_fatal("no memory for a v8::Symbol");
    }
    JS_FreeAtom(ctx, key);
    return symbol;
}

/// `v8::Symbol::ForApi(v8::Isolate*, v8::Local<v8::String>)`: a registry that JavaScript does not see.
V8_EXPORT V8Local _ZN2v86Symbol6ForApiEPNS_7IsolateENS_5LocalINS_6StringEEE(V8Isolate *isolate, V8Local description)
{
    return v8_local(isolate, v8_registered(isolate, &isolate->api_symbols, description, JS_ATOM_TYPE_SYMBOL));
}

/// `v8::Private::New(v8::Isolate*, v8::Local<v8::String>)`: a private symbol of the engine, which no program can see.
V8_EXPORT V8Local _ZN2v87Private3NewEPNS_7IsolateENS_5LocalINS_6StringEEE(V8Isolate *isolate, V8Local name)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    return v8_local(isolate, napi_new_symbol(ctx, name ? JS_DupValue(ctx, v8_get(name)) : js_empty_string(ctx->rt), JS_ATOM_TYPE_PRIVATE));
}

/// `v8::Private::ForApi(v8::Isolate*, v8::Local<v8::String>)`.
V8_EXPORT V8Local _ZN2v87Private6ForApiEPNS_7IsolateENS_5LocalINS_6StringEEE(V8Isolate *isolate, V8Local name)
{
    return v8_local(isolate, v8_registered(isolate, &isolate->api_privates, name, JS_ATOM_TYPE_PRIVATE));
}

/// `v8::Symbol::Description(v8::Isolate*) const`: undefined for a symbol without one.
V8_EXPORT V8Local _ZNK2v86Symbol11DescriptionEPNS_7IsolateE(V8Local this, V8Isolate *isolate)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    return v8_local(isolate, js_symbol_get_description(ctx, v8_get(this)));
}

#define V8_WELL_KNOWN(symbol, atom)                                                    \
    V8_EXPORT V8Local _ZN2v86Symbol##symbol##EPNS_7IsolateE(V8Isolate *isolate)       \
    {                                                                                  \
        return v8_local(isolate, JS_AtomToValue(v8_realm(isolate), JS_ATOM_##atom));  \
    }

/// `v8::Symbol::GetAsyncIterator(v8::Isolate*)` and the other well-known symbols.
V8_WELL_KNOWN(16GetAsyncIterator, Symbol_asyncIterator)
V8_WELL_KNOWN(14GetHasInstance, Symbol_hasInstance)
V8_WELL_KNOWN(21GetIsConcatSpreadable, Symbol_isConcatSpreadable)
V8_WELL_KNOWN(11GetIterator, Symbol_iterator)
V8_WELL_KNOWN(8GetMatch, Symbol_match)
V8_WELL_KNOWN(10GetReplace, Symbol_replace)
V8_WELL_KNOWN(9GetSearch, Symbol_search)
V8_WELL_KNOWN(8GetSplit, Symbol_split)
V8_WELL_KNOWN(14GetToPrimitive, Symbol_toPrimitive)
V8_WELL_KNOWN(14GetToStringTag, Symbol_toStringTag)
V8_WELL_KNOWN(14GetUnscopables, Symbol_unscopables)

/// The primitive that a `Date` or a boxed value holds.
static JSValue v8_boxed(V8Local this)
{
    return WriteBarrier_get(&js_fields(JS_VALUE_GET_OBJ(v8_get(this)), object_data));
}

static double v8_boxed_number(V8Local this)
{
    JSValue value = v8_boxed(this);
    return JS_VALUE_GET_TAG(value) == JS_TAG_INT ? JS_VALUE_GET_INT(value) : JS_VALUE_GET_FLOAT64(value);
}

/// `v8::Date::New(v8::Local<v8::Context>, double)`.
V8_EXPORT V8Local _ZN2v84Date3NewENS_5LocalINS_7ContextEEEd(V8Local context, double time)
{
    JSContext *ctx = v8_context_of(context);
    return v8_local(v8_isolate_of(ctx), JS_NewDate(ctx, time));
}

/// `v8::Date::ValueOf() const`.
V8_EXPORT double _ZNK2v84Date7ValueOfEv(V8Local this)
{
    return v8_boxed_number(this);
}

static V8Local v8_box(V8Isolate *isolate, JSValue primitive)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    JSValue object = JS_ToObject(ctx, primitive);
    JS_FreeValue(ctx, primitive);
    return v8_local(isolate, object);
}

/// `v8::NumberObject::New(v8::Isolate*, double)`.
V8_EXPORT V8Local _ZN2v812NumberObject3NewEPNS_7IsolateEd(V8Isolate *isolate, double value)
{
    return v8_box(isolate, JS_NewNumber(v8_realm(isolate), value));
}

/// `v8::NumberObject::ValueOf() const`.
V8_EXPORT double _ZNK2v812NumberObject7ValueOfEv(V8Local this)
{
    return v8_boxed_number(this);
}

/// `v8::BooleanObject::New(v8::Isolate*, bool)`.
V8_EXPORT V8Local _ZN2v813BooleanObject3NewEPNS_7IsolateEb(V8Isolate *isolate, bool value)
{
    return v8_box(isolate, js_bool(value));
}

/// `v8::BooleanObject::ValueOf() const`.
V8_EXPORT bool _ZNK2v813BooleanObject7ValueOfEv(V8Local this)
{
    return JS_VALUE_GET_BOOL(v8_boxed(this));
}

/// `v8::StringObject::New(v8::Isolate*, v8::Local<v8::String>)`.
V8_EXPORT V8Local _ZN2v812StringObject3NewEPNS_7IsolateENS_5LocalINS_6StringEEE(V8Isolate *isolate, V8Local value)
{
    return v8_box(isolate, lk_dup(v8_value(*value)));
}

/// `v8::StringObject::ValueOf() const`.
V8_EXPORT V8Local _ZNK2v812StringObject7ValueOfEv(V8Local this)
{
    return v8_local(v8_current(), js_dup(v8_boxed(this)));
}

/// `v8::SymbolObject::New(v8::Isolate*, v8::Local<v8::Symbol>)`.
V8_EXPORT V8Local _ZN2v812SymbolObject3NewEPNS_7IsolateENS_5LocalINS_6SymbolEEE(V8Isolate *isolate, V8Local value)
{
    return v8_box(isolate, lk_dup(v8_value(*value)));
}

/// `v8::SymbolObject::ValueOf() const`.
V8_EXPORT V8Local _ZNK2v812SymbolObject7ValueOfEv(V8Local this)
{
    return v8_local(v8_current(), js_dup(v8_boxed(this)));
}

/// The letters of `v8::RegExp::Flags`, from the lowest bit. `l` is a flag of V8 alone.
static const char v8_regexp_letters[] = "gimyusldv";

/// `v8::RegExp::New(v8::Local<v8::Context>, v8::Local<v8::String>, v8::RegExp::Flags)`.
V8_EXPORT V8Local _ZN2v86RegExp3NewENS_5LocalINS_7ContextEEENS1_INS_6StringEEENS0_5FlagsE(V8Local context, V8Local pattern, int flags)
{
    JSContext *ctx = v8_context_of(context);
    char letters[sizeof(v8_regexp_letters)];
    size_t length = 0;
    for (size_t i = 0; v8_regexp_letters[i]; i++) {
        if (flags & 1 << i && v8_regexp_letters[i] != 'l')
            letters[length++] = v8_regexp_letters[i];
    }
    JSValue text = JS_NewStringLen(ctx, letters, length);
    JSValueConst arguments[] = { v8_get(pattern), text };
    JSValue result = JS_IsException(text) ? text : JS_CallConstructor(ctx, ctx->regexp_ctor, 2, arguments);
    JS_FreeValue(ctx, text);
    return v8_local(v8_isolate_of(ctx), result);
}

/// `v8::RegExp::GetSource() const`: what the property `source` says of the compiled pattern.
V8_EXPORT V8Local _ZNK2v86RegExp9GetSourceEv(V8Local this)
{
    V8Isolate *isolate = v8_current();
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    return v8_local(isolate, js_regexp_get_source(ctx, v8_get(this)));
}

/// `v8::RegExp::GetFlags() const`: those of the compiled pattern, whatever the property `flags` says.
V8_EXPORT int _ZNK2v86RegExp8GetFlagsEv(V8Local this)
{
    static const struct {
        int engine;
        int v8;
    } bits[] = {
        { LRE_FLAG_GLOBAL, 1 << 0 },
        { LRE_FLAG_IGNORECASE, 1 << 1 },
        { LRE_FLAG_MULTILINE, 1 << 2 },
        { LRE_FLAG_STICKY, 1 << 3 },
        { LRE_FLAG_UNICODE, 1 << 4 },
        { LRE_FLAG_DOTALL, 1 << 5 },
        { LRE_FLAG_INDICES, 1 << 7 },
        { LRE_FLAG_UNICODE_SETS, 1 << 8 },
    };
    const JSRegExp *pattern = js_get_regexp(v8_realm(v8_current()), v8_get(this), false);
    int engine = pattern ? lre_get_flags(str8(pattern->bytecode)) : 0;
    int flags = 0;
    for (size_t i = 0; i < countof(bits); i++)
        flags |= engine & bits[i].engine ? bits[i].v8 : 0;
    return flags;
}

/// `v8::JSON::Parse(v8::Local<v8::Context>, v8::Local<v8::String>, std::optional<v8::ScriptOrigin>)`. The origin is for
/// V8's debugger.
V8_EXPORT V8Local _ZN2v84JSON5ParseENS_5LocalINS_7ContextEEENS1_INS_6StringEEESt8optionalINS_12ScriptOriginEE(V8Local context, V8Local text)
{
    JSContext *ctx = v8_context_of(context);
    size_t length;
    const char *characters = JS_ToCStringLen(ctx, &length, v8_get(text));
    JSValue result = characters ? JS_ParseJSON(ctx, characters, length, "<json>") : JS_EXCEPTION;
    JS_FreeCString(ctx, characters);
    return v8_local(v8_isolate_of(ctx), result);
}

/// `v8::JSON::Stringify(v8::Local<v8::Context>, v8::Local<v8::Value>, v8::Local<v8::String>)`: "undefined" for what has
/// no text.
V8_EXPORT V8Local _ZN2v84JSON9StringifyENS_5LocalINS_7ContextEEENS1_INS_5ValueEEENS1_INS_6StringEEE(V8Local context, V8Local value,
    V8Local gap)
{
    JSContext *ctx = v8_context_of(context);
    JSValue text = json_stringify(ctx, v8_get(value), JS_UNDEFINED, v8_get_or_undefined(gap));
    return v8_local(v8_isolate_of(ctx), JS_IsException(text) ? text : JS_ToStringFree(ctx, text));
}

/// `v8::String::NewFromTwoByte(v8::Isolate*, unsigned short const*, v8::NewStringType, int)`.
V8_EXPORT V8Local _ZN2v86String14NewFromTwoByteEPNS_7IsolateEPKtNS_13NewStringTypeEi(V8Isolate *isolate, const uint16_t *data, int type,
    int signed_length)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    size_t length = signed_length < 0 ? 0 : signed_length;
    while (signed_length < 0 && data[length])
        length++;
    if (length > JS_STRING_LEN_MAX)
        return NULL;
    return v8_local(isolate, lk_new_utf16(ctx, data, length));
}

/// `v8::String::Concat(v8::Isolate*, v8::Local<v8::String>, v8::Local<v8::String>)`: empty if it becomes too long.
V8_EXPORT V8Local _ZN2v86String6ConcatEPNS_7IsolateENS_5LocalIS0_EES4_(V8Isolate *isolate, V8Local left, V8Local right)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    JSValue text = JS_ConcatString(ctx, JS_DupValue(ctx, v8_get(left)), JS_DupValue(ctx, v8_get(right)));
    if (JS_IsException(text))
        JS_FreeValue(ctx, JS_GetException(ctx));
    return JS_IsException(text) ? NULL : v8_local(isolate, text);
}

/// `v8::String::StringEquals(v8::Local<v8::String>) const`.
V8_EXPORT bool _ZNK2v86String12StringEqualsENS_5LocalIS0_EE(V8Local this, V8Local other)
{
    return JS_IsStrictEqual(v8_realm(v8_current()), v8_get(this), v8_get(other));
}

/// `v8::String::ExternalStringResourceBase`, by its virtual functions: both destructors, `IsCacheable`, `Unaccount`,
/// `EstimateMemoryUsage`, `EstimateSharedMemoryUsage`, `Dispose`, `Lock`, `Unlock`, then `data` and `length` of the two
/// classes that derive from it.
typedef struct V8Resource {
    const struct {
        void (*before[6])(void);
        void (*dispose)(struct V8Resource *);
        void (*locks[2])(void);
        const void *(*data)(const struct V8Resource *);
        size_t (*length)(const struct V8Resource *);
    } *methods;
} V8Resource;

static void v8_resource_dispose(napi_env env, void *data, void *resource)
{
    ((V8Resource *)resource)->methods->dispose(resource);
}

/// `v8::String::NewExternalOneByte(v8::Isolate*, v8::String::ExternalOneByteStringResource*)`.
V8_EXPORT V8Local _ZN2v86String18NewExternalOneByteEPNS_7IsolateEPNS0_29ExternalOneByteStringResourceE(V8Isolate *isolate,
    V8Resource *resource)
{
    napi_value result = NULL;
    size_t length = resource->methods->length(resource);
    if (length > JS_STRING_LEN_MAX)
        return NULL;
    node_api_create_external_string_latin1(isolate->env, (char *)resource->methods->data(resource), length, v8_resource_dispose,
        resource, &result, NULL);
    return v8_from_napi(isolate, result);
}

/// `v8::String::NewExternalTwoByte(v8::Isolate*, v8::String::ExternalStringResource*)`.
V8_EXPORT V8Local _ZN2v86String18NewExternalTwoByteEPNS_7IsolateEPNS0_22ExternalStringResourceE(V8Isolate *isolate, V8Resource *resource)
{
    napi_value result = NULL;
    size_t length = resource->methods->length(resource);
    if (length > JS_STRING_LEN_MAX)
        return NULL;
    node_api_create_external_string_utf16(isolate->env, (char16_t *)resource->methods->data(resource), length, v8_resource_dispose,
        resource, &result, NULL);
    return v8_from_napi(isolate, result);
}

/// `v8::String::Utf8Value` and `v8::String::Value`: null for a value that cannot be converted.
typedef struct V8Characters {
    void *characters;
    size_t length;
} V8Characters;

/// The string of any value. An exception on the way is dropped.
static V8Local v8_string_of(V8Isolate *isolate, V8Local value)
{
    JSContext *ctx = v8_realm(isolate);
    if (!value)
        return NULL;
    V8_UNGATED(ctx);
    JSValue text = JS_ToString(ctx, v8_get(value));
    if (JS_IsException(text)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return NULL;
    }
    return v8_local(isolate, text);
}

/// `v8::String::Utf8Value::Utf8Value(v8::Isolate*, v8::Local<v8::Value>)`.
V8_EXPORT V8Characters *_ZN2v86String9Utf8ValueC1EPNS_7IsolateENS_5LocalINS_5ValueEEE(V8Characters *this, V8Isolate *isolate, V8Local value)
{
    *this = (V8Characters){ 0 };
    size_t mark = v8_open(isolate);
    V8Local text = v8_string_of(isolate, value);
    if (text) {
        this->length = _ZNK2v86String12Utf8LengthV2EPNS_7IsolateE(text, isolate);
        this->characters = malloc(this->length + 1);
        if (!this->characters)
            v8_fatal("no memory for a v8::String::Utf8Value");
        _ZNK2v86String11WriteUtf8V2EPNS_7IsolateEPcmiPm(text, isolate, this->characters, this->length + 1,
            V8_WRITE_NULL_TERMINATE | V8_WRITE_REPLACE_INVALID, NULL);
    }
    v8_close(isolate, mark);
    return this;
}

/// `v8::String::Utf8Value::~Utf8Value()`.
V8_EXPORT V8Characters *_ZN2v86String9Utf8ValueD1Ev(V8Characters *this)
{
    free(this->characters);
    return this;
}

/// `v8::String::Value::Value(v8::Isolate*, v8::Local<v8::Value>)`.
V8_EXPORT V8Characters *_ZN2v86String5ValueC1EPNS_7IsolateENS_5LocalINS_5ValueEEE(V8Characters *this, V8Isolate *isolate, V8Local value)
{
    *this = (V8Characters){ 0 };
    size_t mark = v8_open(isolate);
    V8Local text = v8_string_of(isolate, value);
    if (text) {
        this->length = v8_view(text).length;
        this->characters = malloc((this->length + 1) * sizeof(uint16_t));
        if (!this->characters)
            v8_fatal("no memory for a v8::String::Value");
        _ZNK2v86String7WriteV2EPNS_7IsolateEjjPti(text, isolate, 0, this->length, this->characters, V8_WRITE_NULL_TERMINATE);
    }
    v8_close(isolate, mark);
    return this;
}

/// `v8::String::Value::~Value()`.
V8_EXPORT V8Characters *_ZN2v86String5ValueD1Ev(V8Characters *this)
{
    free(this->characters);
    return this;
}

/// `v8::V8::GetVersion()`.
V8_EXPORT const char *_ZN2v82V810GetVersionEv(void)
{
    return Bun__reported_node_v8_version;
}

/// `Temporal`. The classes are what bindgen makes of `src/temporal/Temporal.bind.ts`, the rest of the namespace is here.
#include <math.h>
#include "../realm.h"

LkValue getDurationConstructor(JSContext *ctx);
LkValue getInstantConstructor(JSContext *ctx);
LkValue getPlainDateConstructor(JSContext *ctx);
LkValue getPlainDateTimeConstructor(JSContext *ctx);
LkValue getPlainTimeConstructor(JSContext *ctx);
LkValue getPlainMonthDayConstructor(JSContext *ctx);
LkValue getPlainYearMonthConstructor(JSContext *ctx);
LkValue getZonedDateTimeConstructor(JSContext *ctx);
LkValue Bun__Temporal__nowInstant(JSContext *ctx, LkCallFrame *frame);
LkValue Bun__Temporal__nowTimeZoneId(JSContext *ctx, LkCallFrame *frame);
LkValue Bun__Temporal__nowPlainDateISO(JSContext *ctx, LkCallFrame *frame);
LkValue Bun__Temporal__nowPlainDateTimeISO(JSContext *ctx, LkCallFrame *frame);
LkValue Bun__Temporal__nowPlainTimeISO(JSContext *ctx, LkCallFrame *frame);
LkValue Bun__Temporal__nowZonedDateTimeISO(JSContext *ctx, LkCallFrame *frame);

uint8_t Bun__Temporal__forFormat(LkValue value, struct IntlTemporal *out);

void lk_temporal_use(void)
{
    atomic_store_explicit(&lk_temporal_reader, Bun__Temporal__forFormat, memory_order_relaxed);
}

static bool temporal_define_tag(JSContext *ctx, JSValueConst object, const char *tag)
{
    JSValue name = JS_NewString(ctx, tag);
    if (JS_IsException(name))
        return false;
    return JS_DefinePropertyValue(ctx, object, JS_ATOM_Symbol_toStringTag, name, JS_PROP_CONFIGURABLE) >= 0;
}

static LkValue temporal_now(JSContext *ctx)
{
    static const struct {
        const char *name;
        LkHostFunction *function;
    } temporal_now_functions[] = {
        { "instant", Bun__Temporal__nowInstant },
        { "timeZoneId", Bun__Temporal__nowTimeZoneId },
        { "plainDateISO", Bun__Temporal__nowPlainDateISO },
        { "plainDateTimeISO", Bun__Temporal__nowPlainDateTimeISO },
        { "plainTimeISO", Bun__Temporal__nowPlainTimeISO },
        { "zonedDateTimeISO", Bun__Temporal__nowZonedDateTimeISO },
    };
    JSValue now = JS_NewObject(ctx);
    if (JS_IsException(now))
        return LK_EMPTY;
    for (uint32_t i = 0; i < countof(temporal_now_functions); i++) {
        JSValue function = lk_new_host_function(ctx, temporal_now_functions[i].name, 0, temporal_now_functions[i].function, false);
        if (JS_IsException(function))
            goto fail;
        if (JS_DefinePropertyValueStr(ctx, now, temporal_now_functions[i].name, function, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            goto fail;
    }
    if (temporal_define_tag(ctx, now, "Temporal.Now"))
        return lk_own(ctx, now);
fail:
    JS_FreeValue(ctx, now);
    return LK_EMPTY;
}

LkValue lk_temporal_object(JSContext *ctx)
{
    static const LkLazyProperty temporal_properties[] = {
        { "Duration", LK_LAZY_VALUE, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, 0, .value = getDurationConstructor },
        { "Instant", LK_LAZY_VALUE, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, 0, .value = getInstantConstructor },
        { "Now", LK_LAZY_VALUE, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, 0, .value = temporal_now },
        { "PlainDate", LK_LAZY_VALUE, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, 0, .value = getPlainDateConstructor },
        { "PlainDateTime", LK_LAZY_VALUE, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, 0, .value = getPlainDateTimeConstructor },
        { "PlainTime", LK_LAZY_VALUE, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, 0, .value = getPlainTimeConstructor },
        { "PlainMonthDay", LK_LAZY_VALUE, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, 0, .value = getPlainMonthDayConstructor },
        { "PlainYearMonth", LK_LAZY_VALUE, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, 0, .value = getPlainYearMonthConstructor },
        { "ZonedDateTime", LK_LAZY_VALUE, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, 0, .value = getZonedDateTimeConstructor },
    };
    lk_temporal_use();
    JSValue temporal = JS_NewObject(ctx);
    if (JS_IsException(temporal))
        return LK_EMPTY;
    if (lk_lazy_define(ctx, temporal, temporal_properties, countof(temporal_properties)) >= 0 && temporal_define_tag(ctx, temporal, "Temporal"))
        return lk_own(ctx, temporal);
    JS_FreeValue(ctx, temporal);
    return LK_EMPTY;
}

static JSValue temporal_date_to_instant(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (JS_GetClassID(this_value) != JS_CLASS_DATE)
        return JS_ThrowTypeError(ctx, "Type error");
    double milliseconds;
    if (JS_ThisTimeValue(ctx, &milliseconds, this_value))
        return JS_EXCEPTION;
    if (isnan(milliseconds))
        return JS_ThrowRangeError(ctx, "Invalid integer number of Epoch Millseconds");
    char text[32];
    int64_t whole = (int64_t)milliseconds;
    snprintf(text, sizeof(text), whole ? "%" PRId64 "000000" : "0", whole);
    JSValue string = JS_NewString(ctx, text);
    if (JS_IsException(string))
        return string;
    JSValue nanoseconds = JS_ToBigInt(ctx, string);
    JS_FreeValue(ctx, string);
    if (JS_IsException(nanoseconds))
        return nanoseconds;
    lk_temporal_use();
    LkRuntime *runtime = lk_runtime_of(JS_GetRuntime(ctx));
    size_t mark = lk_scope_open(runtime);
    LkValue constructor = getInstantConstructor(ctx);
    JSValue instant = constructor == LK_EMPTY ? JS_EXCEPTION : JS_CallConstructor(ctx, lk_decode(constructor), 1, &nanoseconds);
    lk_scope_close(runtime, mark);
    JS_FreeValue(ctx, nanoseconds);
    return instant;
}

/// `Date.prototype.toTemporalInstant`. It stands before `constructor`, as in Bun.
bool lk_temporal_define_date(JSContext *ctx)
{
    static const JSCFunctionListEntry temporal_date_functions[] = {
        JS_CFUNC_DEF("toTemporalInstant", 0, temporal_date_to_instant),
    };
    JSValueConst prototype = ctx->class_proto[JS_CLASS_DATE];
    JSValue constructor = JS_GetProperty(ctx, prototype, JS_ATOM_constructor);
    if (JS_IsException(constructor))
        return false;
    if (JS_DeleteProperty(ctx, prototype, JS_ATOM_constructor, 0) < 0
        || JS_SetPropertyFunctionList(ctx, prototype, temporal_date_functions, countof(temporal_date_functions)) < 0) {
        JS_FreeValue(ctx, constructor);
        return false;
    }
    return JS_DefinePropertyValue(ctx, prototype, JS_ATOM_constructor, constructor, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0;
}

LkValue Bun__Temporal__get(JSContext *ctx, LkValue object, const uint8_t *name, size_t length)
{
    JSAtom atom = JS_NewAtomLen(ctx, (const char *)name, length);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSValue value = JS_GetProperty(ctx, lk_decode(object), atom);
    JS_FreeAtom(ctx, atom);
    return JS_IsException(value) ? LK_EMPTY : lk_own(ctx, value);
}

LkValue Bun__Temporal__toBigInt(JSContext *ctx, LkValue value)
{
    JSValue result = JS_ToBigInt(ctx, lk_decode(value));
    return JS_IsException(result) ? LK_EMPTY : lk_own(ctx, result);
}

LkValue Bun__Temporal__toPrimitiveString(JSContext *ctx, LkValue value)
{
    JSValue result = JS_ToPrimitive(ctx, lk_decode(value), HINT_STRING);
    return JS_IsException(result) ? LK_EMPTY : lk_own(ctx, result);
}

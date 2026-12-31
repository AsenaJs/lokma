/// The functions of the engine that bytecode calls by number: LinkTimeConstant. After initLater() of m_linkTimeConstants and the host functions beside it in runtime/JSGlobalObject.cpp and
/// runtime/JSMicrotask.cpp (two-clause BSD); setPrototypeDirect, setPrototypeDirectOrThrow and copyDataProperties are written from what the stock bun shows, their files are closed.
/// In the unit of the engine. No program can reach one of them as a value.
#include "RealmPromises.h"
#include "JSCoroutine.h"
#include "JSPropertyNameEnumerator.h"
#include "JSSegmentedVariableObject.h"

JSValue getByValWithThis(JSGlobalObject *ctx, JSValue base, JSValue subscript, JSValue thisValue);
void putByValWithThis(JSGlobalObject *ctx, JSValue base, JSValue subscript, JSValue thisValue, JSValue value, bool isStrictMode);
bool opInByVal(JSGlobalObject *ctx, JSValue base, JSValue property, ArrayProfile *profile);

static JSPromise *linkTime_promise(JSValueConst v) { return (JSPromise *)(void *)JSValue_asCell(v); }
static JSValue linkTime_done(JSContext *ctx, JSValue result) { return JS_HasException(ctx) ? JS_EXCEPTION : result; }

static JSValue linkTime_resolvePromiseWithFirstResolvingFunctionCallCheck(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JSPromise_resolve(ctx, linkTime_promise(argv[0]), argv[1]);
    return linkTime_done(ctx, JS_UNDEFINED);
}
static JSValue linkTime_rejectPromiseWithFirstResolvingFunctionCallCheck(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JSPromise_reject(ctx->rt, linkTime_promise(argv[0]), argv[1]);
    return JS_UNDEFINED;
}
static JSValue linkTime_fulfillPromiseWithFirstResolvingFunctionCallCheck(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JSPromise_fulfill(ctx->rt, linkTime_promise(argv[0]), argv[1]);
    return JS_UNDEFINED;
}
static JSValue linkTime_newResolvedPromise(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JSPromise *p = JSPromise_create(ctx->rt, JSGlobalObject_promiseStructure(ctx));
    JSValue result = js_dup(JSValue_fromCell(p));
    JSPromise_resolve(ctx, p, argv[0]);
    if (!JS_HasException(ctx))
        return result;
    JS_FreeValue(ctx, result);
    return JS_EXCEPTION;
}
static JSValue linkTime_newRejectedPromise(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JSPromise *p = JSPromise_create(ctx->rt, JSGlobalObject_promiseStructure(ctx));
    JSValue result = js_dup(JSValue_fromCell(p));
    JSPromise_reject(ctx->rt, p, argv[0]);
    return result;
}
static JSValue linkTime_asyncFunctionDrive(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    asyncFunctionDrive(ctx, (JSObject *)(void *)JSValue_asCell(argv[1]), argv[0]);
    return linkTime_done(ctx, JS_UNDEFINED);
}
static JSValue linkTime_createPrivateSymbol(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    StringImpl *description = JSString_value(ctx, (JSString *)(void *)JSValue_asCell(argv[0]));
    StringImpl *name = description ? SymbolImpl_create(ctx->rt, VM_atomStringTable(ctx->rt), description, true) : NULL;
    Symbol *symbol = name ? Symbol_createFromImpl(ctx->rt, name) : NULL;
    if (name)
        StringImpl_deref(ctx->rt, name);
    return symbol ? js_dup(JSValue_fromCell(symbol)) : JS_ThrowOutOfMemory(ctx);
}

/// `__proto__: v` in a literal: what is neither an object nor null is passed over.
static JSValue linkTime_setPrototypeDirect(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    if ((JS_IsObject(argv[0]) || JS_IsNull(argv[0])) && !JSObject_setPrototypeOrdinary(ctx, (JSObject *)(void *)JSValue_asCell(self), argv[0]))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}
static JSValue linkTime_setPrototypeDirectOrThrow(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    if (!JS_IsObject(argv[0]) && !JS_IsNull(argv[0]))
        return JS_ThrowTypeError(ctx, "The value of the superclass's prototype property is not an object or null.");
    return linkTime_setPrototypeDirect(ctx, self, argc, argv);
}

/// `this` is the target. Source, the number of the set of names that are left out, and further names that the program computed.
static JSValue linkTime_copyDataProperties(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JSValue without = JS_UNDEFINED;
    bool isGood = true;
    if (argc > 1) {
        const CallFrame *caller = CallFrame_callerFrame(ctx->rt->fields.topCallFrame, &(struct EntryFrame *){ ctx->rt->fields.topEntryFrame });
        const InlineCallFrame *merged = JITCode_isOptimizingJIT(CodeBlock_jitType(caller->codeBlock)) ? CodeBlock_codeOrigin(caller->codeBlock, caller->callSiteIndex).inlineCallFrame : NULL;
        const UnlinkedCodeBlock *u = (merged ? merged->baselineCodeBlock : caller->codeBlock)->unlinkedCode;
        const __typeof__(*u->constantIdentifierSets) *names = &u->constantIdentifierSets[JS_VALUE_GET_INT(argv[1])];
        without = JS_NewObjectProto(ctx, JS_NULL);
        isGood = !JS_IsException(without);
        for (uint32_t i = 0; isGood && i < names->count; i++)
            isGood = JS_DefinePropertyValue(ctx, without, names->names[i], JS_NULL, JS_PROP_C_W_E) >= 0;
        for (int i = 2; isGood && i < argc; i++) {
            JSAtom name = JS_ValueToAtom(ctx, argv[i]);
            isGood = name != JS_ATOM_NULL && JS_DefinePropertyValue(ctx, without, name, JS_NULL, JS_PROP_C_W_E) >= 0;
            JS_FreeAtom(ctx, name);
        }
    }
    isGood = isGood && JS_CopyDataProperties(ctx, self, argv[0], without, false) >= 0;
    JS_FreeValue(ctx, without);
    return isGood ? JS_UNDEFINED : JS_EXCEPTION;
}

/// `new SuppressedError(error, suppressed)` of the bytecode of `using`: no program reaches it, and a stop stays a stop.
static JSValue linkTime_SuppressedError(JSContext *ctx, JSValueConst newTarget, int argc, JSValueConst *argv)
{
    return js_new_suppressed_error(ctx, argv[0], argv[1]);
}

static bool linkTime_checkProxy(JSContext *ctx, JSValueConst self)
{
    if (js_is_object(self) && JSValue_asCell(self)->type == ProxyObjectType)
        return true;
    JS_ThrowTypeError(ctx, "not a proxy");
    return false;
}
static JSValue linkTime_performProxyObjectHas(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)argc;
    if (!linkTime_checkProxy(ctx, self))
        return JS_EXCEPTION;
    bool found = opInByVal(ctx, self, argv[0], NULL);
    return JS_HasException(ctx) ? JS_EXCEPTION : js_bool(found);
}
static JSValue linkTime_performProxyObjectGet(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)argc;
    if (!linkTime_checkProxy(ctx, self))
        return JS_EXCEPTION;
    JSValue result = getByValWithThis(ctx, self, argv[0], argv[1]);
    return result == ValueException || JS_HasException(ctx) ? JS_EXCEPTION : js_dup(result);
}
static JSValue linkTime_performProxyObjectSetStrict(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)argc;
    if (!linkTime_checkProxy(ctx, self))
        return JS_EXCEPTION;
    putByValWithThis(ctx, self, argv[0], argv[1], argv[2], true);
    return linkTime_done(ctx, JS_UNDEFINED);
}
static JSValue linkTime_performProxyObjectSetSloppy(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)argc;
    if (!linkTime_checkProxy(ctx, self))
        return JS_EXCEPTION;
    putByValWithThis(ctx, self, argv[0], argv[1], argv[2], false);
    return linkTime_done(ctx, JS_UNDEFINED);
}

/// The constant, made at the first question.
JSValue JSGlobalObject_makeLinkTimeConstant(JSGlobalObject *ctx, LinkTimeConstant which)
{
#define FUNCTION(name, length) case LinkTimeConstant_##name: made = JS_NewCFunction(ctx, linkTime_##name, #name, length); break;
    JSValue made = JS_UNDEFINED;
    switch ((int)which) {
    default:
        made = js_library_linkTimeConstant(ctx, which);
        break;
    FUNCTION(resolvePromiseWithFirstResolvingFunctionCallCheck, 2)
    FUNCTION(rejectPromiseWithFirstResolvingFunctionCallCheck, 2)
    FUNCTION(fulfillPromiseWithFirstResolvingFunctionCallCheck, 2)
    FUNCTION(newResolvedPromise, 1)
    FUNCTION(newRejectedPromise, 1)
    FUNCTION(asyncFunctionDrive, 2)
    FUNCTION(createPrivateSymbol, 1)
    FUNCTION(setPrototypeDirect, 1)
    FUNCTION(setPrototypeDirectOrThrow, 1)
    FUNCTION(copyDataProperties, 2)
    FUNCTION(importModule, 3)
    case LinkTimeConstant_performProxyObjectHas:
    case LinkTimeConstant_performProxyObjectHasByVal:
        made = JS_NewCFunction(ctx, linkTime_performProxyObjectHas, "", 1);
        break;
    case LinkTimeConstant_performProxyObjectGet:
    case LinkTimeConstant_performProxyObjectGetByVal:
        made = JS_NewCFunction(ctx, linkTime_performProxyObjectGet, "", 2);
        break;
    case LinkTimeConstant_performProxyObjectSetStrict:
    case LinkTimeConstant_performProxyObjectSetByValStrict:
        made = JS_NewCFunction(ctx, linkTime_performProxyObjectSetStrict, "", 3);
        break;
    case LinkTimeConstant_performProxyObjectSetSloppy:
    case LinkTimeConstant_performProxyObjectSetByValSloppy:
        made = JS_NewCFunction(ctx, linkTime_performProxyObjectSetSloppy, "", 3);
        break;
    case LinkTimeConstant_SuppressedError:
        made = JS_NewCFunction2(ctx, linkTime_SuppressedError, "SuppressedError", 2, JS_CFUNC_constructor, 0);
        break;
    case LinkTimeConstant_emptyPropertyNameEnumerator:
        made = js_dup(JSValue_fromCell(VM_emptyPropertyNameEnumerator(ctx->rt)));
        break;
    case LinkTimeConstant_evalFunction:
        made = js_dup(ctx->eval_obj);
        break;
    case LinkTimeConstant_sentinelString:
        made = js_dup(JSValue_fromCell(VM_texts(ctx->rt)->smallStrings.sentinelString));
        break;
    }
#undef FUNCTION
    if (!JSValue_isCell(made) || made == ValueException)
        return ValueEmpty;
    JSGlobalObject_setLinkTimeConstant(ctx->rt, ctx, which, made);
    JS_FreeValue(ctx, made);
    return made;
}

/// The resolving functions of a promise as functions in C: their NativeExecutables and the way from the frame. After JSPromise.cpp (promiseResolvingFunctionResolve and its five neighbours) and VM.cpp of
/// JavaScriptCore (two-clause and three-clause BSD). Needs NativeExecutable.c.
#include "JSPromise.h"
#include "NativeExecutable.h"
#include "JSGlobalObject.h"
enum { PromiseAtom_none,
#define DEF(name, str) PromiseAtom_##name,
#include "quickjs-atom.h"
#undef DEF
};

static JSValue callee(JSGlobalObject *ctx, ResolvingFunctionKind kind, int argc, const JSValue *argv)
{
    JSCell *f = JSValue_asCell(VM_fields(ctx->rt)->topCallFrame->callee);
    JSPromise_callResolvingFunction(ctx, (JSFunctionWithFields *)(void *)f, kind, argc ? argv[0] : ValueUndefined);
    return ValueUndefined;
}
#define ONE(name) static JSValue name(JSGlobalObject *ctx, JSValue thisValue, int argc, const JSValue *argv) { return (void)thisValue, callee(ctx, ResolvingFunction_##name, argc, argv); }
ONE(Resolve) ONE(Reject) ONE(FirstResolve) ONE(FirstReject) ONE(ResolveWithInternalMicrotask) ONE(RejectWithInternalMicrotask)
#undef ONE
JSCell *JSPromise_resolvingFunctionExecutable(JSGlobalObject *ctx, ResolvingFunctionKind kind)
{
    static NativeFunction *const functions[numberOfResolvingFunctions] = { Resolve, Reject, FirstResolve, FirstReject, ResolveWithInternalMicrotask, RejectWithInternalMicrotask };
    HostFunctionKey key = HostFunctionKey_forCFunction((void *)functions[kind], PromiseAtom_empty_string, 1, JS_CFUNC_generic, 0);
    return (JSCell *)(void *)VM_getHostFunction(ctx, &key, NULL, NoIntrinsic, NULL, 1);
}

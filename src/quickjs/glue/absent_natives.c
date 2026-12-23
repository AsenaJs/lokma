/// Natives of `bun:internal-for-testing` and of `require("bun:test")` that src/jsc/bindings/InternalForTesting.cpp, ZigSourceProvider.cpp and
/// JSCommonJSModule.cpp had on JavaScriptCore, and `JSC__SourceProvider__deref`. Lokma's memory has no domains (`--hardened-malloc` is of
/// JavaScriptCore's allocator), so no address lies in a range of its own.

#include "../builtins.h"

#include <stdlib.h>

JSValue lk_test_module(JSContext *ctx, JSValueConst filename);

/// `require("bun:test")` from CommonJS: what `Bun.jest(filename)` answers.
LkValue jsFunctionRequireTestModule(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst filename = frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED;
    return lk_own(ctx, lk_test_module(ctx, filename));
}

/// Whether the source of a function knows where its lines start: its bytecode says where it lies, from the parse or out of the bytecode of a
/// compiled program. undefined for what is no function of JavaScript.
LkValue jsSourceHasLineStarts(JSContext *ctx, LkCallFrame *frame)
{
    JSFunctionBytecode *bytecode = frame->argc ? JS_GetFunctionBytecode(lk_decode(frame->argv[0])) : NULL;
    return bytecode ? lk_bool(bytecode->line_num > 0) : LK_UNDEFINED;
}

/// With AddressSanitizer: reads memory that was freed, which the sanitizer has to report. Without it: nothing.
LkValue jsFunction_readFreedStringUnderASAN(JSContext *ctx, LkCallFrame *frame)
{
#if __has_feature(address_sanitizer)
    char *volatile freed = malloc(16);
    freed[0] = 'f';
    free(freed);
    return lk_peek(JS_NewInt32(ctx, freed[0]));
#else
    return LK_UNDEFINED;
#endif
}

/// quickjs-ng has no source providers, so no reference to one is ever held.
void JSC__SourceProvider__deref(void *provider)
{
}

LkValue jsFunction_bytesAreInDedicatedRange(JSContext *ctx, LkCallFrame *frame)
{
    return LK_FALSE;
}

LkValue jsFunction_nativeBlockIsInDedicatedRange(JSContext *ctx, LkCallFrame *frame)
{
    double size;
    if (JS_ToFloat64(ctx, &size, frame->argc ? lk_decode(frame->argv[0]) : JS_UNDEFINED) < 0)
        return LK_EMPTY;
    if (!(size >= 0 && size <= 1024 * 1024 * 1024)) {
        JS_ThrowRangeError(ctx, "The size must be between 0 and 1 GB");
        return LK_EMPTY;
    }
    return LK_FALSE;
}

static LkValue absent_natives_no_domains(JSContext *ctx)
{
    JS_ThrowPlainError(ctx, "Lokma's memory has no domains");
    return LK_EMPTY;
}

LkValue jsFunction_domainOfBytes(JSContext *ctx, LkCallFrame *frame)
{
    return absent_natives_no_domains(ctx);
}

LkValue jsFunction_addressOfPart(JSContext *ctx, LkCallFrame *frame)
{
    return absent_natives_no_domains(ctx);
}

/// No way to allocate leads to a domain: an object without properties.
LkValue jsFunction_domainsOfAllocators(JSContext *ctx, LkCallFrame *frame)
{
    return lk_own(ctx, JS_NewObject(ctx));
}

/// undefined, as in a build of Bun without domains.
LkValue jsFunction_cellsAmongOtherKinds(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

#include "executable.h"
#include "StringImpl.h"
#include "VM.h"
#include <string.h>
#include "JSGlobalObject.h"
#include "frame.h"
#include "InlineCacheCompilerWanted.h"
#include <stdio.h>
#include <stdlib.h>

static unsigned hits[4][2], superHits[2];

static bool matchesAccess(const CallFrame *frame, PerformProxyObject what, unsigned byVal)
{
    const char *names[4][2] = {
        [PerformProxyObject_Has] = { "named", "has" },
        [PerformProxyObject_Get] = { "read", "load" },
        [PerformProxyObject_SetStrict] = { "strict", "strictVal" },
        [PerformProxyObject_SetSloppy] = { "write", "store" },
    };
    const CallFrame *caller = frame->callerFrame;
    CodeBlock *code = caller ? caller->codeBlock : NULL;
    JITType tier = getenv("FTL") ? JITType_FTLJIT : JITType_DFGJIT;
    if (!code || CodeBlock_jitType(code) != tier)
        return false;
    const InlineCallFrame *merged = CodeBlock_codeOrigin(code, caller->callSiteIndex).inlineCallFrame;
    FunctionExecutable *owner = (merged ? merged->baselineCodeBlock : code)->ownerExecutable;
    if (!owner || !owner->unlinkedExecutable || !owner->unlinkedExecutable->name)
        return false;
    StringImpl *name = JSAtom_impl(code->vm, owner->unlinkedExecutable->name);
    const char *expected = names[what][byVal];
    return name && StringView_equal(StringImpl_view(name), (StringView){ expected, (uint32_t)strlen(expected), true });
}

static void count(JSGlobalObject *ctx, PerformProxyObject what, unsigned counters[2])
{
    CallFrame *frame = VM_fields(JS_GetRuntime(ctx))->topCallFrame;
    if (!frame)
        return;
    for (unsigned i = 0; i < 2; i++) {
        JSObject *fn = JSGlobalObject_performProxyObjectFunctionConcurrently(ctx, what, i);
        if (fn && frame->callee == JSValue_fromCell(fn) && (!getenv("DFG") || matchesAccess(frame, what, i)))
            counters[i]++;
    }
}

JSValue __real_getByValWithThis(JSGlobalObject *, JSValue, JSValue, JSValue);
JSValue __wrap_getByValWithThis(JSGlobalObject *ctx, JSValue base, JSValue key, JSValue receiver)
{
    count(ctx, PerformProxyObject_Get, receiver == base ? hits[PerformProxyObject_Get] : superHits);
    return __real_getByValWithThis(ctx, base, key, receiver);
}

bool __real_opInByVal(JSGlobalObject *, JSValue, JSValue, ArrayProfile *);
bool __wrap_opInByVal(JSGlobalObject *ctx, JSValue base, JSValue key, ArrayProfile *profile)
{
    count(ctx, PerformProxyObject_Has, hits[PerformProxyObject_Has]);
    return __real_opInByVal(ctx, base, key, profile);
}

void __real_putByValWithThis(JSGlobalObject *, JSValue, JSValue, JSValue, JSValue, bool);
void __wrap_putByValWithThis(JSGlobalObject *ctx, JSValue base, JSValue key, JSValue receiver, JSValue value, bool strict)
{
    PerformProxyObject what = strict ? PerformProxyObject_SetStrict : PerformProxyObject_SetSloppy;
    count(ctx, what, hits[what]);
    __real_putByValWithThis(ctx, base, key, receiver, value, strict);
}

__attribute__((destructor)) static void report(void)
{
    if (!getenv("DFG")) {
        fprintf(stderr, "super id=%u val=%u\n", superHits[0], superHits[1]);
        if (superHits[0] < 100 || superHits[1] < 100)
            abort();
    }
    const char *names[] = { "has", "get", "strict", "sloppy" };
    for (unsigned i = 0; i < 4; i++)
        fprintf(stderr, "%s id=%u val=%u\n", names[i], hits[i][0], hits[i][1]);
    for (unsigned i = 0; i < 4; i++)
        if (((getenv("DFG") || i != PerformProxyObject_Has) && hits[i][0] < 100) || hits[i][1] < 100)
            abort();
}

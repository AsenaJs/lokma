#include "VM.h"
#include "WeakClasses.h"
#include "JSGlobalObject.h"
#include "options.h"
#include "Interpreter.h"
#include "CLoopStack.h"
#include "doors.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LOKMA_CLOOP
#error "cloop_vm.c must be compiled with -DLOKMA_CLOOP=1"
#endif

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); exit(1); } } while (0)

_Noreturn void core_door(const char *name)
{
    fprintf(stderr, "no body yet: %s\n", name);
    fflush(NULL);
    _Exit(70);
}
_Noreturn void StandIn_stop(const char *name) { core_door(name); }
void beforeBirth(VM *vm) { (void)vm; }

static JSValue evalChecked(JSContext *ctx, const char *code)
{
    JSValue val = JS_Eval(ctx, code, strlen(code), "cloop_vm.js", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(val)) {
        JSValue exc = JS_GetException(ctx);
        const char *str = JS_ToCString(ctx, exc);
        fprintf(stderr, "unexpected exception in %.100s: %s\n", code, str ? str : "<null>");
        JS_FreeCString(ctx, str);
        JS_FreeValue(ctx, exc);
        exit(1);
    }
    return val;
}

static int64_t evalInt(JSContext *ctx, const char *code)
{
    JSValue val = evalChecked(ctx, code);
    int64_t out = 0;
    CHECK(!JS_ToInt64(ctx, &out, val));
    JS_FreeValue(ctx, val);
    return out;
}

static void checkEvalStr(JSContext *ctx, const char *code, const char *expected)
{
    JSValue val = evalChecked(ctx, code);
    const char *str = JS_ToCString(ctx, val);
    CHECK(str != NULL);
    if (strcmp(str, expected)) {
        fprintf(stderr, "expected '%s', got '%s'\n", expected, str);
        exit(1);
    }
    JS_FreeCString(ctx, str);
    JS_FreeValue(ctx, val);
}

static void drainJobs(JSRuntime *rt)
{
    JSContext *ctx = NULL;
    while (JS_IsJobPending(rt))
        CHECK(JS_ExecutePendingJob(rt, &ctx) >= 0);
}

static uint32_t activeStateDepth(const CLoopStack *stack)
{
    uint32_t depth = 0;
    for (const CLoopSavedState *s = stack->activeStates; s; s = s->prev)
        depth++;
    return depth;
}

static __attribute__((noinline, no_sanitize("address"))) void wipeCStack(void)
{
    volatile char scratch[16384];
    for (size_t i = 0; i < sizeof scratch; i++)
        scratch[i] = 0;
}

static JSValue nativeCollectNoCStack(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv)
{
    (void)thisVal, (void)argc, (void)argv;
    VM *vm = JS_GetRuntime(ctx);
    CLoopStack *stack = VM_cloopStack(vm);
    CHECK(stack->activeStates != NULL);
    CHECK((uintptr_t)CLoopStack_currentStackPointer(stack) < (uintptr_t)CLoopStack_highAddress(stack));
    VM_finalizeSynchronousJSExecution(vm);
    Heap_setStackOrigin(vm, NULL);
    Heap_collectNow(vm, CollectionScope_Full);
    Heap_setStackOrigin(vm, endOfThreadStack);
    return JS_NewInt32(ctx, (int32_t)activeStateDepth(stack));
}

static __attribute__((noinline)) void placeInEmulatedRegisterAndUnprotect(JSContext *ctx, VM *vm, CLoopSavedState *state, JSValue *outKeptRef, JSValue *outDeadRef)
{
    JSValue kept = JS_NewObject(ctx);
    CHECK(!JS_IsException(kept));
    CHECK(JS_SetPropertyStr(ctx, kept, "tag", JS_NewInt32(ctx, 4242)) >= 0);

    JSValue dead = JS_NewObject(ctx);
    CHECK(!JS_IsException(dead));
    CHECK(JS_SetPropertyStr(ctx, dead, "tag", JS_NewInt32(ctx, 9999)) >= 0);

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue weakRefCtor = JS_GetPropertyStr(ctx, global, "WeakRef");
    CHECK(!JS_IsException(weakRefCtor));
    *outKeptRef = JS_CallConstructor(ctx, weakRefCtor, 1, &kept);
    CHECK(!JS_IsException(*outKeptRef));
    *outDeadRef = JS_CallConstructor(ctx, weakRefCtor, 1, &dead);
    CHECK(!JS_IsException(*outDeadRef));
    JS_FreeValue(ctx, weakRefCtor);
    JS_FreeValue(ctx, global);

    state->registers[2] = kept;
    JS_FreeValue(ctx, kept);
    JS_FreeValue(ctx, dead);
}

static JSValue nativeTestEmulatedRegisterRoots(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv)
{
    (void)thisVal, (void)argc, (void)argv;
    VM *vm = JS_GetRuntime(ctx);
    CLoopStack *stack = VM_cloopStack(vm);
    CHECK(stack->activeStates != NULL);
    CHECK(stack->activeStates->registers[5] != 0);

    uint64_t savedReg2 = stack->activeStates->registers[2];
    JSValue keptRef = JS_UNDEFINED;
    JSValue deadRef = JS_UNDEFINED;
    placeInEmulatedRegisterAndUnprotect(ctx, vm, stack->activeStates, &keptRef, &deadRef);
    wipeCStack();

    VM_finalizeSynchronousJSExecution(vm);
    Heap_setStackOrigin(vm, NULL);
    Heap_collectNow(vm, CollectionScope_Full);
    Heap_setStackOrigin(vm, endOfThreadStack);

    stack->activeStates->registers[2] = savedReg2;

    JSValue global = JS_GetGlobalObject(ctx);
    CHECK(JS_SetPropertyStr(ctx, global, "__regKeptRef", keptRef) >= 0);
    CHECK(JS_SetPropertyStr(ctx, global, "__regDeadRef", deadRef) >= 0);
    JS_FreeValue(ctx, global);
    return JS_NewInt32(ctx, 1);
}

static uintptr_t reentrySPs[8];
static uint32_t reentryDepths[8];
static uint32_t reentryCount;

static JSValue nativeReenter(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv)
{
    (void)thisVal;
    CHECK(argc >= 2);
    VM *vm = JS_GetRuntime(ctx);
    CLoopStack *stack = VM_cloopStack(vm);
    uintptr_t spBefore = (uintptr_t)CLoopStack_currentStackPointer(stack);
    uint32_t depth = activeStateDepth(stack);
    CHECK(reentryCount < 8);
    if (reentryCount > 0) {
        CHECK(spBefore < reentrySPs[reentryCount - 1]);
        CHECK(depth == reentryDepths[reentryCount - 1] + 1);
    } else {
        CHECK(depth == 1);
    }
    reentrySPs[reentryCount] = spBefore;
    reentryDepths[reentryCount] = depth;
    reentryCount++;

    JSValue arg = argv[1];
    JSValue res = JS_Call(ctx, argv[0], JS_UNDEFINED, 1, &arg);

    reentryCount--;
    CHECK((uintptr_t)CLoopStack_currentStackPointer(stack) == spBefore);
    CHECK(activeStateDepth(stack) == depth);
    return res;
}

static void installHelpers(JSContext *ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    CHECK(JS_SetPropertyStr(ctx, global, "collectNoCStack", JS_NewCFunction(ctx, nativeCollectNoCStack, "collectNoCStack", 0)) >= 0);
    CHECK(JS_SetPropertyStr(ctx, global, "testEmulatedRegisterRoots", JS_NewCFunction(ctx, nativeTestEmulatedRegisterRoots, "testEmulatedRegisterRoots", 0)) >= 0);
    CHECK(JS_SetPropertyStr(ctx, global, "reenter", JS_NewCFunction(ctx, nativeReenter, "reenter", 2)) >= 0);
    JS_FreeValue(ctx, global);
}

static void testRecursionLimitAndRecovery(JSRuntime *rt, JSContext *ctx)
{
    CLoopStack *stack = VM_cloopStack(rt);
    CHECK(CLoopStack_currentStackPointer(stack) == CLoopStack_highAddress(stack));
    CHECK(stack->activeStates == NULL);

    checkEvalStr(ctx,
        "let caught = '';"
        "function boom(n) { return 1 + boom(n + 1); }"
        "try { boom(0); } catch (e) { caught = e.name + ':' + e.message; }"
        "caught",
        "RangeError:Maximum call stack size exceeded.");
    CHECK(CLoopStack_currentStackPointer(stack) == CLoopStack_highAddress(stack));
    CHECK(stack->activeStates == NULL);

    const char overflow[] = "(function inf(x){ return 1 + inf(x + 1); })(0)";
    JSValue uncaught = JS_Eval(ctx, overflow, sizeof overflow - 1, "overflow.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_IsException(uncaught));
    JSValue exc = JS_GetException(ctx);
    const char *msg = JS_ToCString(ctx, exc);
    CHECK(msg != NULL && strstr(msg, "RangeError") && strstr(msg, "Maximum call stack size exceeded"));
    JS_FreeCString(ctx, msg);
    JS_FreeValue(ctx, exc);
    CHECK(CLoopStack_currentStackPointer(stack) == CLoopStack_highAddress(stack));
    CHECK(stack->activeStates == NULL);
    CHECK(evalInt(ctx, "20 + 22") == 42);

    JS_SetMaxStackSize(rt, 64 * 1024);
    int64_t smallDepth = evalInt(ctx,
        "let d1 = 0;"
        "function rec1() { d1++; return 1 + rec1(); }"
        "try { rec1(); } catch (e) { if (!(e instanceof RangeError)) throw e; }"
        "d1");
    JS_SetMaxStackSize(rt, 256 * 1024);
    int64_t bigDepth = evalInt(ctx,
        "let d2 = 0;"
        "function rec2() { d2++; return 1 + rec2(); }"
        "try { rec2(); } catch (e) { if (!(e instanceof RangeError)) throw e; }"
        "d2");
    CHECK(smallDepth > 10);
    CHECK(bigDepth > smallDepth * 2);

    JS_SetMaxStackSize(rt, 64 * 1024);
    CHECK(evalInt(ctx,
        "'use strict';"
        "function tailSum(n, acc) { return n === 0 ? acc : tailSum(n - 1, acc + 1); }"
        "tailSum(50000, 0)") == 50000);
    CHECK(evalInt(ctx,
        "'use strict';"
        "function tailApply(n, acc) { return n === 0 ? acc : tailApply(...[n - 1, acc + 1]); }"
        "tailApply(3000, 0)") == 3000);

    checkEvalStr(ctx,
        "function manyParams(a0,a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11,a12,a13,a14,a15,a16,a17,a18,a19,a20,a21,a22,a23,a24,a25,a26,a27,a28,a29,a30,a31) {"
        "  return 1 + manyParams();"
        "}"
        "try { manyParams(); 'none'; } catch (e) { e.name; }",
        "RangeError");

    checkEvalStr(ctx,
        "function target() { return arguments.length; }"
        "const big = new Array(20000);"
        "try { target.apply(null, big); 'none'; } catch (e) { e.name; }",
        "RangeError");

    JS_SetMaxStackSize(rt, JS_DEFAULT_STACK_SIZE);
    CHECK(CLoopStack_currentStackPointer(stack) == CLoopStack_highAddress(stack));
    CHECK(stack->activeStates == NULL);
    puts("ok recursion, tail calls, arity/varargs overflow");
}

static void testGCLiveRoots(JSRuntime *rt, JSContext *ctx)
{
    bool prevVerify = Options.verifyGC;
    bool prevVerifyHeap = Options.verifyHeap;
    bool prevScribble = Options.scribbleFreeCells;
    Options.verifyGC = true;
    Options.verifyHeap = true;
    Options.scribbleFreeCells = true;

    checkEvalStr(ctx,
        "let keptRef, deadRef;"
        "function makeDead() { let d = { dead: 1 }; deadRef = new WeakRef(d); }"
        "function inner(obj, depth) {"
        "  let localBox = { carry: obj, step: depth };"
        "  if (depth > 0) return inner(localBox, depth - 1);"
        "  collectNoCStack();"
        "  return localBox;"
        "}"
        "function run() {"
        "  let kept = { secret: 1337, nested: { label: 'alive' } };"
        "  keptRef = new WeakRef(kept);"
        "  makeDead();"
        "  let top = inner(kept, 8);"
        "  let cur = top;"
        "  while (cur.carry) cur = cur.carry;"
        "  return cur.secret + ':' + cur.nested.label + ':' + (keptRef.deref() === kept) + ':' + (deadRef.deref() === undefined);"
        "}"
        "run()",
        "1337:alive:true:true");

    checkEvalStr(ctx,
        "testEmulatedRegisterRoots();"
        "const k = __regKeptRef.deref();"
        "const d = __regDeadRef.deref();"
        "(k !== undefined && k.tag === 4242) + ':' + (d === undefined)",
        "true:true");

    Options.verifyGC = prevVerify;
    Options.verifyHeap = prevVerifyHeap;
    Options.scribbleFreeCells = prevScribble;
    CLoopStack *stack = VM_cloopStack(rt);
    CHECK(CLoopStack_currentStackPointer(stack) == CLoopStack_highAddress(stack));
    CHECK(stack->activeStates == NULL);
    puts("ok GC live roots on CLoopStack and emulated registers");
}

static void testReentryAndExceptions(JSRuntime *rt, JSContext *ctx)
{
    CLoopStack *stack = VM_cloopStack(rt);
    reentryCount = 0;

    CHECK(evalInt(ctx,
        "function js3(x) { const d = collectNoCStack(); if (d !== 3) throw new Error('depth ' + d); return x * 10 + 3; }"
        "function js2(x) { return reenter(js3, x * 10 + 2); }"
        "function js1(x) { return reenter(js2, x * 10 + 1); }"
        "js1(4)") == 4123);
    CHECK(reentryCount == 0);
    CHECK(CLoopStack_currentStackPointer(stack) == CLoopStack_highAddress(stack));
    CHECK(stack->activeStates == NULL);

    checkEvalStr(ctx,
        "let log = [];"
        "function t3(x) { log.push('t3:' + x); throw new Error('cross-reentry'); }"
        "function t2(x) {"
        "  try { return reenter(t3, x + 1); }"
        "  finally { log.push('t2-finally'); }"
        "}"
        "function t1(x) {"
        "  try { return reenter(t2, x + 1); }"
        "  catch (e) { log.push('caught:' + e.message); return log.join(','); }"
        "}"
        "t1(1)",
        "t3:3,t2-finally,caught:cross-reentry");
    CHECK(reentryCount == 0);
    CHECK(CLoopStack_currentStackPointer(stack) == CLoopStack_highAddress(stack));
    CHECK(stack->activeStates == NULL);

    const char deep[] =
        "function u3() { throw 'uncaught-deep'; }"
        "function u2() { return reenter(u3, 0); }"
        "function u1() { return reenter(u2, 0); }"
        "u1()";
    JSValue uncaught = JS_Eval(ctx, deep, sizeof deep - 1, "reentry_throw.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_IsException(uncaught));
    JSValue exc = JS_GetException(ctx);
    const char *msg = JS_ToCString(ctx, exc);
    CHECK(msg != NULL && !strcmp(msg, "uncaught-deep"));
    JS_FreeCString(ctx, msg);
    JS_FreeValue(ctx, exc);
    CHECK(VM_fields(rt)->topCallFrame == NULL);
    CHECK(VM_fields(rt)->topEntryFrame == NULL);
    CHECK(CLoopStack_currentStackPointer(stack) == CLoopStack_highAddress(stack));
    CHECK(stack->activeStates == NULL);
    CHECK(evalInt(ctx, "100 + 23") == 123);
    puts("ok nested C/JS reentry and exception unwinding");
}

static void testWidePolymorphicAndFeatures(JSRuntime *rt, JSContext *ctx)
{
    char wideSrc[8192];
    size_t pos = 0;
    pos += (size_t)snprintf(wideSrc + pos, sizeof wideSrc - pos, "function wideFn(base) {\n");
    for (int i = 0; i < 160; i++)
        pos += (size_t)snprintf(wideSrc + pos, sizeof wideSrc - pos, "  let v%d = base + %d;\n", i, i);
    pos += (size_t)snprintf(wideSrc + pos, sizeof wideSrc - pos, "  let acc = 0;\n");
    for (int i = 0; i < 160; i++)
        pos += (size_t)snprintf(wideSrc + pos, sizeof wideSrc - pos, "  acc += v%d;\n", i);
    pos += (size_t)snprintf(wideSrc + pos, sizeof wideSrc - pos,
        "  try { if (base < 0) throw acc; } catch (e) { return -e; }\n"
        "  return acc;\n"
        "}\n"
        "wideFn(1) + wideFn(-1)");
    CHECK(pos < sizeof wideSrc);
    CHECK(evalInt(ctx, wideSrc) == 320);

    CHECK(evalInt(ctx,
        "function f0(x) { return x + 1; }"
        "function f1(x) { return x + 2; }"
        "function mk(k) { return function(x) { return x + k; }; }"
        "const proxy = new Proxy(f0, { apply(t, th, a) { return t.apply(th, a) + 10; } });"
        "const fns = [f0, f1, mk(3), mk(4), Math.abs, proxy];"
        "let total = 0;"
        "for (let r = 0; r < 6; r++)"
        "  for (let i = 0; i < fns.length; i++)"
        "    total += fns[i](i);"
        "total") == 216);

    checkEvalStr(ctx,
        "function sw(v) {"
        "  switch (v) { case 0: return 'z'; case 1: return 'o'; case 2: return 't'; default: return 'd'; }"
        "}"
        "function swc(c) {"
        "  switch (c) { case 'a': return 1; case 'b': return 2; case 'c': return 3; default: return 0; }"
        "}"
        "function sws(s) {"
        "  switch (s) { case 'alpha': return 10; case 'beta': return 20; default: return 30; }"
        "}"
        "sw(2) + ':' + swc('b') + ':' + sws('beta')",
        "t:2:20");

    checkEvalStr(ctx,
        "function* gen(n) { for (let i = 0; i < n; i++) yield i * i; }"
        "let out = [];"
        "for (const x of gen(5)) out.push(x);"
        "out.join(',')",
        "0,1,4,9,16");

    JS_FreeValue(ctx, evalChecked(ctx,
        "globalThis.asyncOut = '';"
        "async function runAsync() {"
        "  const a = await Promise.resolve(19);"
        "  const b = await Promise.resolve(23);"
        "  globalThis.asyncOut = String(a + b);"
        "}"
        "runAsync();"));
    drainJobs(rt);
    checkEvalStr(ctx, "globalThis.asyncOut", "42");

    checkEvalStr(ctx,
        "class Base { constructor(x) { this.x = x; } }"
        "class Sub extends Base { constructor(x, y) { super(x); this.y = y; } }"
        "const inst = new Sub(7, 8);"
        "inst.x + ':' + inst.y + ':' + (inst instanceof Base) + ':' + (inst instanceof Sub)",
        "7:8:true:true");

    CLoopStack *stack = VM_cloopStack(rt);
    CHECK(CLoopStack_currentStackPointer(stack) == CLoopStack_highAddress(stack));
    CHECK(stack->activeStates == NULL);
    puts("ok wide16, polymorphic calls, switches, generators, async, classes");
}

int main(void)
{
    Options_initialize();
    CHECK(!Options.useJIT);
    CHECK(!Options.useBaselineJIT);
    CHECK(!Options.useDFGJIT);
    CHECK(!Options.useFTLJIT);

    JSRuntime *rt = JS_NewRuntime();
    CHECK(rt != NULL);
    JSContext *ctx = JS_NewContext(rt);
    CHECK(ctx != NULL);
    installHelpers(ctx);

    testRecursionLimitAndRecovery(rt, ctx);
    testGCLiveRoots(rt, ctx);
    testReentryAndExceptions(rt, ctx);
    testWidePolymorphicAndFeatures(rt, ctx);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    puts("ALL CLOOP VM TESTS PASSED");
    return 0;
}

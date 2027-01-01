#include "NativeExecutable.c"
#include <assert.h>

static JSValue identity(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    assert(ctx && argc == 1 && argv[0] == ValueTrue);
    return receiver;
}

static JSValue withMagic(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv, int magic)
{
    assert(magic == 37);
    return identity(ctx, receiver, argc, argv);
}

static int finalized;
static void finalize(void *opaque)
{
    assert(opaque == &finalized);
    finalized++;
}

static JSValue closure(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv, int magic, void *opaque)
{
    assert(opaque == &finalized && !finalized && argv[255] == ValueUndefined);
    return withMagic(ctx, receiver, argc, argv, magic);
}

void *js_malloc(JSContext *ctx, size_t size)
{
    assert(ctx && size == 256 * sizeof(JSValue));
    return malloc(size);
}

void js_free(JSContext *ctx, void *ptr)
{
    assert(ctx && ptr);
    free(ptr);
}

int main(void)
{
    static VM vm;
    static JSGlobalObject ctx;
    ctx.rt = &vm;
    CallFrame frame = { 0 };
    vm.fields.topCallFrame = &frame;
    NativeExecutable e = { .magic = 37 };
    JSFunction f = { .executableOrRareData = (uintptr_t)&e };
    frame.callee = JSValue_fromCell(&f.object.cell);
    JSValue argument = ValueTrue;
    JSValue newTarget = frame.callee;
    for (int magic = 0; magic < 2; magic++) {
        HostFunctionKey key = {
            .function = magic ? callConstructorWithMagicAsFunction : callConstructorAsFunction,
            .cproto = magic ? JS_CFUNC_constructor_or_func_magic : JS_CFUNC_constructor_or_func,
        };
        e.target.any = magic ? (void *)withMagic : (void *)identity;
        assert(key.function(&ctx, newTarget, 1, &argument) == ValueUndefined);
        assert(constructorFor(&key)(&ctx, newTarget, 1, &argument) == newTarget);
    }
    JSNativeClosure c = { .target = closure, .opaque = &finalized, .finalize = finalize, .magic = 37, .length = 256 };
    frame.callee = JSValue_fromCell(&c.function.object.cell);
    assert(runClosure(&ctx, newTarget, 1, &argument) == newTarget);
    assert(!finalized);
    JSNativeClosure_destroy(&vm, &c.function.object.cell);
    assert(finalized == 1);
    return 0;
}

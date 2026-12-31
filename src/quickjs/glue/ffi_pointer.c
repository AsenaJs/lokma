#include "../bindgen.h"
#include "../lokma.h"

BINDGEN_HOST_CALL LkValue FFI__ptr__slowpath(JSContext *ctx, LkValue this_value, const LkValue *arguments, size_t count);
void FFI__ptr__put(JSContext *ctx, LkValue object);

/// A buffer whose address `ptr()` of `bun:ffi` gave to a function that is still running. The address is a number, so it
/// does not keep the buffer alive, and `native(ptr(new Uint8Array(8)))` would read freed memory.
typedef struct FfiRoot {
    const CallFrame *frame;
    const void *function;
    const uint8_t *place;
    JSValue buffer;
} FfiRoot;

typedef struct FfiPointers {
    FfiRoot *roots;
    int count;
    int size;
    bool has_job;
} FfiPointers;

static void ffi_pointers_release(JSRuntime *rt, void *state)
{
    FfiPointers *pointers = state;
    while (pointers->count)
        JS_FreeValueRT(rt, pointers->roots[--pointers->count].buffer);
    js_free_rt(rt, pointers->roots);
    pointers->roots = NULL;
    pointers->size = 0;
}

static const LkStateOps ffi_pointers_ops = {
    .size = sizeof(FfiPointers),
    .release = ffi_pointers_release,
};

static bool ffi_pointer_is_running(JSRuntime *rt, const FfiRoot *root)
{
    for (const CallFrame *frame = js_top_frame(rt); frame; frame = js_caller_frame(frame))
        if (frame == root->frame)
            return JS_IsObject(js_frame_function(frame)) && JS_VALUE_GET_PTR(js_frame_function(frame)) == root->function;
    return false;
}

/// Lets go of the buffers of functions that have returned, or that wait in an `await` or a `yield`.
static void ffi_pointers_prune(JSRuntime *rt, FfiPointers *pointers)
{
    FfiRoot *gone = NULL;
    int left = 0, gone_count = 0;
    for (int i = 0; i < pointers->count; i++) {
        FfiRoot root = pointers->roots[i];
        if (ffi_pointer_is_running(rt, &root)) {
            pointers->roots[left++] = root;
        } else {
            if (!gone)
                gone = js_malloc_rt(rt, sizeof(*gone) * (pointers->count - i));
            if (gone)
                gone[gone_count++] = root;
            else
                pointers->roots[left++] = root;
        }
    }
    pointers->count = left;
    while (gone_count)
        JS_FreeValueRT(rt, gone[--gone_count].buffer);
    js_free_rt(rt, gone);
}

static JSValue ffi_pointers_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    FfiPointers *pointers = lk_runtime_state(ctx->rt, LK_UNIT_FFI, &ffi_pointers_ops);
    pointers->has_job = false;
    ffi_pointers_prune(ctx->rt, pointers);
    return JS_UNDEFINED;
}

/// The innermost function on the stack that is JavaScript. Native code can call `ptr()` too, as in `buffers.map(ptr)`.
static const CallFrame *ffi_pointer_caller(JSRuntime *rt)
{
    const CallFrame *frame = js_top_frame(rt);
    while (frame && !(JS_IsObject(js_frame_function(frame)) && js_class_has_bytecode(js_class_of(JS_VALUE_GET_OBJ(js_frame_function(frame))))))
        frame = js_caller_frame(frame);
    return frame;
}

/// Keeps `buffer` until the caller returns. The same call in the same function, as in a loop, replaces the one it had.
static bool ffi_pointer_keep(JSContext *ctx, JSValueConst buffer)
{
    JSRuntime *rt = ctx->rt;
    const CallFrame *frame = ffi_pointer_caller(rt);
    if (!frame)
        return true;
    FfiPointers *pointers = lk_runtime_state(rt, LK_UNIT_FFI, &ffi_pointers_ops);
    ffi_pointers_prune(rt, pointers);
    FfiRoot root = { frame, JS_VALUE_GET_PTR(js_frame_function(frame)), js_frame_place(frame), JS_DupValue(ctx, buffer) };
    for (int i = 0; i < pointers->count; i++) {
        FfiRoot *other = &pointers->roots[i];
        if (other->frame == root.frame && other->place == root.place) {
            JSValue replaced = other->buffer;
            other->buffer = root.buffer;
            JS_FreeValue(ctx, replaced);
            return true;
        }
    }
    if (js_resize_array(ctx, (void **)&pointers->roots, sizeof(root), &pointers->size, pointers->count + 1)) {
        JS_FreeValue(ctx, root.buffer);
        return false;
    }
    pointers->roots[pointers->count++] = root;
    if (!pointers->has_job) {
        if (JS_EnqueueJob(ctx, ffi_pointers_job, 0, NULL) < 0)
            return false;
        pointers->has_job = true;
    }
    return true;
}

/// `ptr(buffer, byteOffset)`. An error is an answer like any other: `bun:ffi` throws it.
static LkValue ffi_pointer(JSContext *ctx, LkCallFrame *frame)
{
    LkValue address = FFI__ptr__slowpath(ctx, frame->this_value, frame->argv, frame->argc);
    if (address != LK_EMPTY && JS_IsNumber(lk_decode(address)) && !ffi_pointer_keep(ctx, lk_decode(frame->argv[0])))
        return LK_EMPTY;
    return address;
}

/// Gives `Bun.FFI` its `ptr`.
void FFI__ptr__put(JSContext *ctx, LkValue object)
{
    JSValue function = lk_new_host_function(ctx, "ptr", 1, ffi_pointer, false);
    if (!JS_IsException(function))
        JS_DefinePropertyValueStr(ctx, lk_decode(object), "ptr", function, JS_PROP_C_W_E);
}

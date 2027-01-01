/// Runs the code: pieces of the C stack, calls in and out, traps, and the works that are too large for an operation.

/// `w` is the word at `ip`. `mem` and `size` are those of the memory of `in`, read again after everything that can change them.
#define WASM_PARAMS const uint64_t *ip, uint64_t *fp, uint8_t *mem, uint64_t size, WasmInstance *in, WasmRun *run, uint64_t w
typedef WASM_CC int (*WasmHandler)(WASM_PARAMS);
static const WasmHandler wasm_table[WASM_OP_COUNT];

/// A call from JavaScript: `result` is what it gives.
typedef struct WasmCall {
    int argc;
    JSValueConst *argv;
    JSValue result;
} WasmCall;

/// How many slots a value has.
static uint32_t wasm_width(uint8_t type)
{
    return type == WASM_V128 ? 2 : 1;
}

static uint8_t wasm_nothing[8];
/// The memory of an instance without one.
static WasmMemory wasm_no_memory = { .data = wasm_nothing };

#define WASM_SIGN32 0x80000000u
#define WASM_SIGN64 0x8000000000000000u

static inline float wasm_f32(uint64_t slot)
{
    uint32_t bits = (uint32_t)slot;
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static inline double wasm_f64(uint64_t slot)
{
    double value;
    memcpy(&value, &slot, sizeof(value));
    return value;
}

static inline uint64_t wasm_bits32(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static inline uint64_t wasm_bits64(double value)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

/// A NaN if one of them is one, and `-0` below `0`.
#define WASM_MIN_MAX(bits, type) \
    static inline type wasm_min##bits(type a, type b) { return a != a || b != b ? a + b : a < b ? a : b < a ? b : signbit(a) ? a : b; } \
    static inline type wasm_max##bits(type a, type b) { return a != a || b != b ? a + b : a > b ? a : b > a ? b : signbit(a) ? b : a; }
WASM_MIN_MAX(32, float)
WASM_MIN_MAX(64, double)
#undef WASM_MIN_MAX

/// The bytes of a memory are in the order of the smallest first, whatever the machine does.
#define WASM_ACCESS(type, swap) \
    static inline type wasm_read_##type(const uint8_t *at) { type value; memcpy(&value, at, sizeof(value)); return swap(value); } \
    static inline void wasm_write_##type(uint8_t *at, type value) { value = swap(value); memcpy(at, &value, sizeof(value)); }
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
WASM_ACCESS(uint8_t, )
WASM_ACCESS(uint16_t, __builtin_bswap16)
WASM_ACCESS(uint32_t, __builtin_bswap32)
WASM_ACCESS(uint64_t, __builtin_bswap64)
#else
WASM_ACCESS(uint8_t, )
WASM_ACCESS(uint16_t, )
WASM_ACCESS(uint32_t, )
WASM_ACCESS(uint64_t, )
#endif
#undef WASM_ACCESS

static no_inline int wasm_trap(WasmInstance *in, WasmTrap what)
{
    static const char *const texts[] = {
        [WASM_UNREACHABLE] = "Unreachable code should not be executed",
        [WASM_OUT_OF_MEMORY_BOUNDS] = "Out of bounds memory access",
        [WASM_OUT_OF_TABLE_BOUNDS] = "Out of bounds table access",
        [WASM_DIVISION_BY_ZERO] = "Division by zero",
        [WASM_OVERFLOW] = "Integer overflow",
        [WASM_BAD_TRUNC] = "Out of bounds Trunc operation",
        [WASM_NO_ENTRY] = "Out of bounds call_indirect",
        [WASM_WRONG_TYPE] = "call_indirect to a signature that does not match",
    };
    wasm_throw(in->ctx, JS_CLASS_WASM_RUNTIME_ERROR, true, "%s", texts[what]);
    return -1;
}

/// Lets the counter of interrupts run as far as the time that a large piece of work takes. A step of a loop counts one, and so do `per` of the `size`
/// units. The next step that counts asks the host, or wasm_pay() does it at once.
static void wasm_charge(JSContext *ctx, uint64_t size, uint32_t per)
{
    js_count_down(ctx, min_int64(size / per, 1 << 20));
}
#define WASM_BYTES 4096
#define WASM_ENTRIES 128
#define WASM_STEPS 8

static WasmState *wasm_state(JSRuntime *rt);

#include "wasm_pages.h"

static WasmState *wasm_state(JSRuntime *rt)
{
    if (!rt->wasm) {
        rt->wasm = js_mallocz_rt(rt, sizeof(*rt->wasm));
        if (rt->wasm)
            rt->wasm->reservation_limit = WASM_RUNTIME_BYTES;
    }
    return rt->wasm;
}

static void js_free_wasm_state(JSRuntime *rt)
{
    if (rt->wasm) {
        js_free_rt(rt, rt->wasm->values);
        js_free_rt(rt, rt->wasm->kept);
        js_free_rt(rt, rt->wasm);
        rt->wasm = NULL;
    }
}

/// An `externref` in a slot: this number, and the place in WasmState.values in the low half. Null is 0.
#define WASM_HANDLE 0xef5a000000000000u
#define WASM_IS_HANDLE(bits) ((bits) >> 32 == WASM_HANDLE >> 32)
#ifndef WASM_FIRST_SWEEP
#define WASM_FIRST_SWEEP 1024
#endif

/// Frees the values that no slot names any more. A number in a slot that only looks like a handle keeps a value, which does no harm.
static void wasm_sweep(JSRuntime *rt, WasmState *state)
{
    uint8_t *named = js_mallocz_rt(rt, state->value_count / 8 + 1);
    uint32_t left = 0;

    if (!named) {
        state->sweep_at = state->sweep_at > UINT32_MAX / 2 ? UINT32_MAX : state->sweep_at * 2;
        return;
    }
    for (const WasmRun *run = state->top; run; run = run->previous)
        for (const uint64_t *slot = run->base; run->has_values && slot < run->end; slot++)
            if (WASM_IS_HANDLE(*slot) && (uint32_t)*slot < state->value_count)
                named[(uint32_t)*slot / 8] |= 1 << (uint32_t)*slot % 8;
    for (uint32_t i = 0; i < state->value_count; i++) {
        JSValue value = state->values[i];
        if (JS_VALUE_GET_TAG(value) == JS_TAG_UNINITIALIZED)
            continue;
        if (named[i / 8] >> i % 8 & 1) {
            left++;
            continue;
        }
        state->values[i] = JS_MKVAL(JS_TAG_UNINITIALIZED, (int32_t)state->value_free);
        state->value_free = i + 1;
        JS_FreeValueRT(rt, value);
    }
    js_free_rt(rt, named);
    state->sweep_at = max_uint32(WASM_FIRST_SWEEP, left > UINT32_MAX / 2 ? UINT32_MAX : left * 2);
}

/// Gives a value a place and writes the handle into a slot of a piece that runs.
static int wasm_hold(JSContext *ctx, JSValueConst value, uint64_t *slot)
{
    JSRuntime *rt = ctx->rt;
    WasmState *state = rt->wasm;
    uint32_t i;

    if (JS_IsNull(value)) {
        *slot = 0;
        return 0;
    }
    if (!state->value_free && state->value_count >= max_uint32(state->sweep_at, WASM_FIRST_SWEEP))
        wasm_sweep(rt, state);
    if (state->value_free) {
        i = state->value_free - 1;
        state->value_free = JS_VALUE_GET_PAYLOAD(state->values[i]);
    } else {
        if (state->value_count == state->value_room) {
            uint32_t room = state->value_room ? state->value_room * 2 : 16;
            JSValue *values = room > INT32_MAX ? NULL : js_realloc_rt(rt, state->values, sizeof(JSValue) * room);
            if (!values) {
                JS_ThrowOutOfMemory(ctx);
                return -1;
            }
            state->values = values;
            state->value_room = room;
        }
        i = state->value_count++;
    }
    state->values[i] = js_dup(value);
    *slot = WASM_HANDLE | i;
    return 0;
}

static JSValueConst wasm_held(JSRuntime *rt, uint64_t slot)
{
    return slot ? rt->wasm->values[(uint32_t)slot] : JS_NULL;
}

static JSValue wasm_self(const WasmInstance *in)
{
    return JS_MKPTR(JS_TAG_OBJECT, in->self);
}

/// Another instance whose function comes into a slot of `in` lives until nothing runs any more.
static int wasm_keep(WasmInstance *in, WasmFunc *func)
{
    WasmState *state = in->ctx->rt->wasm;

    if (!func || func->in == in || func->in->is_kept)
        return 0;
    if (state->kept_count == state->kept_room) {
        uint32_t room = state->kept_room ? state->kept_room * 2 : 8;
        JSObject **kept = js_realloc_rt(in->ctx->rt, state->kept, sizeof(*kept) * room);
        if (!kept) {
            JS_ThrowOutOfMemory(in->ctx);
            return -1;
        }
        state->kept = kept;
        state->kept_room = room;
    }
    js_dup(wasm_self(func->in));
    state->kept[state->kept_count++] = func->in->self;
    func->in->is_kept = true;
    return 0;
}

/// Lets go of everything that slots have named. A finalizer may be called by it, but none runs WebAssembly.
static void wasm_let_go(JSRuntime *rt, WasmState *state)
{
    JSValue *values = state->values;
    JSObject **kept = state->kept;
    uint32_t value_count = state->value_count, kept_count = state->kept_count;

    if (likely(!values && !kept))
        return;
    state->values = NULL;
    state->kept = NULL;
    state->value_count = state->value_room = state->value_free = state->sweep_at = 0;
    state->kept_count = state->kept_room = 0;
    for (uint32_t i = 0; i < value_count; i++)
        if (JS_VALUE_GET_TAG(values[i]) != JS_TAG_UNINITIALIZED)
            JS_FreeValueRT(rt, values[i]);
    for (uint32_t i = 0; i < kept_count; i++) {
        ((WasmInstance *)js_fields(kept[i], opaque))->is_kept = false;
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, kept[i]));
    }
    js_free_rt(rt, values);
    js_free_rt(rt, kept);
}

/// No script can call a function with a vector, and no such function calls a script.
static int wasm_refuse_vectors(JSContext *ctx, const WasmFuncType *type)
{
    if (likely(!type->has_vector))
        return 0;
    JS_ThrowTypeError(ctx, "an exported wasm function cannot contain an invalid parameter or return value");
    return -1;
}

/// The result of an export as JavaScript sees it: the value itself, or an array if there are several.
static int wasm_give_results(WasmInstance *in, const WasmFuncDef *def, const uint8_t *types, const uint64_t *slots, WasmCall *call)
{
    JSContext *ctx = in->ctx;

    if (def->results == 0) {
        call->result = JS_UNDEFINED;
        return 0;
    }
    if (def->results == 1) {
        call->result = wasm_to_js(in, types[0], slots[0]);
        return JS_IsException(call->result) ? -1 : 0;
    }
    call->result = JS_NewArray(ctx);
    if (JS_IsException(call->result))
        return -1;
    for (uint32_t i = 0; i < def->results; i++) {
        JSValue value = wasm_to_js(in, types[i], slots[i]);
        if (JS_IsException(value) || JS_DefinePropertyValueUint32(ctx, call->result, i, value, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, call->result);
            call->result = JS_EXCEPTION;
            return -1;
        }
    }
    return 0;
}

static int wasm_call_link(WasmInstance *in, const WasmLink *link, uint32_t index, uint64_t *slots);

/// Enters the code at `ip`. The functions of wasm_table keep no register for who calls them (WASM_CC), and on arm64 clang forgets that x19 is one of them:
/// a function whose frame has no fixed size may find its variables through it, and reads wrong ones after the call. So this one has a frame of fixed
/// size, whatever the flags are, and it stays a function of its own.
static no_inline int wasm_enter(WasmInstance *in, WasmRun *run, const uint64_t *ip, uint64_t *fp)
{
    const uint64_t w = *ip;
    return wasm_table[(uint16_t)w](ip, fp, in->memory->data, in->memory->size, in, run, w);
}

/// Runs a function on a new piece of the stack, or an import that is called from outside. The operands come from `call`, or they lie in `slots`, where the results go then.
static no_inline int wasm_run(WasmInstance *in, const WasmFuncDef *def, uint64_t *slots, WasmCall *call)
{
    static const uint64_t end = WASM_OP_exit;
    JSContext *ctx = in->ctx;
    JSRuntime *rt = ctx->rt;
    WasmState *state = rt->wasm;
    const WasmFuncType *type = wasm_type_of(in, def->type);
    const uint8_t *types = WASM_LIST(in->module, type_bytes, uint8_t) + type->at;
    size_t room = (size_t)def->frame + WASM_ROOM;
    int status = -1;

    if (call && wasm_refuse_vectors(ctx, type))
        return -1;
    if (js_check_stack_overflow(rt, room * sizeof(uint64_t) + 1024)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    uint64_t piece[room];
    WasmRun run = { .previous = state->top, .has_values = in->module->has_values, .base = piece, .end = piece + room };
    memset(piece, 0, sizeof(uint64_t) * (run.has_values ? room : (size_t)def->locals + WASM_RECORD));
    js_dup(wasm_self(in));
    state->top = &run;
    if (call) {
        for (uint32_t i = 0; i < def->params; i++)
            if (wasm_from_js(ctx, in, types[i], i < (uint32_t)call->argc ? call->argv[i] : JS_UNDEFINED, &piece[i]))
                goto done;
    } else {
        memcpy(piece, slots, sizeof(uint64_t) * def->params);
    }
    if (unlikely(js_poll_interrupts(ctx)))
        goto done;
    if (def->start == WASM_NONE) {
        status = wasm_call_link(in, in->links + (def - in->defs), def - in->defs, piece);
    } else {
        piece[def->locals] = (uintptr_t)&end;
        piece[def->locals + 1] = (uintptr_t)piece;
        status = wasm_enter(in, &run, in->code + def->start, piece);
    }
    if (status == 0) {
        if (call)
            status = wasm_give_results(in, def, types + type->params, piece, call);
        else
            memcpy(slots, piece, sizeof(uint64_t) * def->results);
    }
done:
    state->top = run.previous;
    if (!state->top)
        wasm_let_go(rt, state);
    JS_FreeValueRT(rt, wasm_self(in));
    return status;
}

/// Looks at one value of an iteration and takes it over. Not 0 with an exception ends the iteration.
typedef int WasmVisitor(JSContext *ctx, JSValue value, void *opaque);

/// Shows everything that a value iterates over to `visit`, one by one. -1 with an exception, 0 without. An iterator of the engine can go on without an
/// end and without a script, so each step asks whether to stop, and then no script is called any more.
static int wasm_iterate(JSContext *ctx, JSValueConst iterable, WasmVisitor *visit, void *opaque)
{
    JSValue method = JS_GetProperty(ctx, iterable, JS_ATOM_Symbol_iterator), iterator, next;
    int status = 0, is_done = false;

    if (JS_IsException(method))
        return -1;
    if (!JS_IsFunction(ctx, method)) {
        JS_FreeValue(ctx, method);
        JS_ThrowTypeError(ctx, "Type error");
        return -1;
    }
    iterator = JS_GetIterator2(ctx, iterable, method);
    JS_FreeValue(ctx, method);
    if (JS_IsException(iterator))
        return -1;
    next = JS_GetProperty(ctx, iterator, JS_ATOM_next);
    if (JS_IsException(next))
        status = -1;
    while (!status) {
        if (js_poll_interrupts(ctx)) {
            status = -1;
            break;
        }
        JSValue value = JS_IteratorNext(ctx, iterator, next, 0, NULL, &is_done);
        if (JS_IsException(value)) {
            status = -1;
        } else if (is_done) {
            JS_FreeValue(ctx, value);
            break;
        } else if (visit(ctx, value, opaque)) {
            JS_IteratorClose(ctx, iterator, true);
            status = -1;
        }
    }
    JS_FreeValue(ctx, next);
    JS_FreeValue(ctx, iterator);
    return status;
}

/// The first `room` values of an iteration, and how many there were.
typedef struct WasmValues {
    JSValue *values;
    uint32_t room;
    int64_t count;
} WasmValues;

static int wasm_keep_value(JSContext *ctx, JSValue value, void *opaque)
{
    WasmValues *kept = opaque;

    if (kept->count < kept->room)
        kept->values[kept->count] = value;
    else
        JS_FreeValue(ctx, value);
    kept->count++;
    return 0;
}

/// Calls a function of JavaScript that `in` has imported. The results go to `caller`, which keeps the instances of functions among them.
static no_inline int wasm_call_host(WasmInstance *caller, WasmInstance *in, JSValueConst callee, const WasmFuncType *type, uint64_t *slots)
{
    JSContext *ctx = in->ctx;
    const uint8_t *types = WASM_LIST(in->module, type_bytes, uint8_t) + type->at;
    uint32_t count = type->params;
    JSValue result;

    if (wasm_refuse_vectors(ctx, type))
        return -1;
    if (js_check_stack_overflow(ctx->rt, sizeof(JSValue) * (count + type->results + 1) + 1024)) {
        JS_ThrowStackOverflow(ctx);
        return -1;
    }
    JSValue args[count + 1];
    for (uint32_t i = 0; i < count; i++) {
        args[i] = wasm_to_js(in, types[i], slots[i]);
        if (JS_IsException(args[i])) {
            while (i--)
                JS_FreeValue(ctx, args[i]);
            return -1;
        }
    }
    result = JS_Call(ctx, callee, JS_UNDEFINED, count, vc(args));
    for (uint32_t i = 0; i < count; i++)
        JS_FreeValue(ctx, args[i]);
    if (JS_IsException(result))
        return -1;
    types += count;
    if (type->results == 0) {
        JS_FreeValue(ctx, result);
        return 0;
    }
    if (type->results == 1) {
        int status = wasm_from_js(ctx, caller, types[0], result, &slots[0]);
        JS_FreeValue(ctx, result);
        return status;
    }
    JSValue values[type->results];
    WasmValues list = { values, type->results, 0 };
    int status;
    for (uint32_t i = 0; i < type->results; i++)
        values[i] = JS_UNDEFINED;
    status = wasm_iterate(ctx, result, wasm_keep_value, &list);
    JS_FreeValue(ctx, result);
    if (!status && list.count != type->results) {
        JS_ThrowTypeError(ctx, "Incorrect number of values returned to Wasm from JS");
        status = -1;
    }
    for (uint32_t i = 0; i < type->results && !status; i++)
        status = wasm_from_js(ctx, caller, types[i], values[i], &slots[i]);
    for (uint32_t i = 0; i < type->results; i++)
        JS_FreeValue(ctx, values[i]);
    return status;
}

/// Calls a function of any instance for `in`. Its instance is held as long as it runs, even if the call empties the entry of the table that named it.
static int wasm_call_func(WasmInstance *in, WasmFunc *func, uint64_t *slots)
{
    WasmInstance *other = func->in;
    const WasmFuncDef *def = other->defs + func->index;
    int status;

    if (def->start != WASM_NONE) {
        const WasmFuncType *type = wasm_type_of(other, def->type);
        bool gives_func = other != in && type->gives_func;
        const uint8_t *types = WASM_LIST(other->module, type_bytes, uint8_t) + type->at + type->params;
        if (gives_func)
            js_dup(wasm_self(other));
        status = wasm_run(other, def, slots, NULL);
        if (gives_func) {
            for (uint32_t i = 0, at = 0; !status && i < type->results; at += wasm_width(types[i++]))
                if (types[i] == WASM_FUNCREF)
                    status = wasm_keep(in, (WasmFunc *)(uintptr_t)slots[at]);
            JS_FreeValueRT(in->ctx->rt, wasm_self(other));
        }
        return status;
    }
    js_dup(wasm_self(other));
    status = wasm_call_host(in, other, WriteBarrier_get(&other->links[func->index].callee), wasm_type_of(other, def->type), slots);
    JS_FreeValueRT(in->ctx->rt, wasm_self(other));
    return status;
}

static int wasm_call_link(WasmInstance *in, const WasmLink *link, uint32_t index, uint64_t *slots)
{
    if (link->func)
        return wasm_call_func(in, link->func, slots);
    return wasm_call_host(in, in, WriteBarrier_get(&link->callee), wasm_type_of(in, in->defs[index].type), slots);
}

/// Whether two functions of different modules have the same type.
static no_inline bool wasm_same_type(const WasmModule *m1, uint32_t t1, const WasmModule *m2, uint32_t t2)
{
    const WasmFuncType *a = &WASM_LIST(m1, types, WasmFuncType)[t1], *b = &WASM_LIST(m2, types, WasmFuncType)[t2];

    if (m1 == m2)
        return t1 == t2;
    return a->params == b->params && a->results == b->results
        && !memcmp(WASM_LIST(m1, type_bytes, uint8_t) + a->at, WASM_LIST(m2, type_bytes, uint8_t) + b->at, a->params + a->results);
}

/// Where a reference to the function `index` leads: an import that comes from another instance is a function of that one.
static WasmFunc *wasm_func_of(WasmInstance *in, uint32_t index)
{
    const WasmModule *module = in->module;

    if (index < module->imported_funcs && in->links[index].func)
        return in->links[index].func;
    return &in->funcs[in->defs[index].ref];
}

/// `owner` is what leads to the function: its object, or that of a table.
static void wasm_hold_func(const JSObject *owner, WasmFunc *func)
{
    js_edge_hold(func->in->ctx->rt, owner, wasm_self(func->in));
    func->in->uses++;
}

static void wasm_free_instance_block(JSRuntime *rt, WasmInstance *in)
{
    if (--in->uses == 0)
        js_free_rt(rt, in);
}

static void wasm_drop_func(JSRuntime *rt, WasmFunc *func)
{
    WasmInstance *in = func->in;

    js_edge_drop(rt, wasm_self(in));
    wasm_free_instance_block(rt, in);
}

static void wasm_release_memory(JSRuntime *rt, WasmMemory *memory, bool owns)
{
    if (owns && --memory->owners == 0) {
        wasm_free_bytes(rt, memory->data, memory->room, memory->size, memory->kind);
        memory->data = wasm_nothing;
        memory->room = 0;
        memory->kind = WASM_IN_BLOCK;
    }
    if (--memory->uses == 0)
        js_free_rt(rt, memory);
}

/// A buffer lets go of its bytes, at once or, if native code has them, when the host says so. They are those of the memory, or bytes that the memory
/// has moved away from.
static void *wasm_free_buffer(JSRuntime *rt, void *opaque, void *data, size_t size)
{
    WasmMemory *memory = opaque;

    if (size)
        return NULL;
    if (data != wasm_nothing && data != memory->data)
        wasm_free_left(rt, memory, data);
    wasm_release_memory(rt, memory, data != wasm_nothing && data == memory->data);
    return NULL;
}

/// Bytes that native code uses, behind a buffer that growing has detached. They stay as long as the buffer.
typedef struct WasmHeldBytes {
    WasmMemory *memory;
    void *data;
} WasmHeldBytes;

static void *wasm_free_held_bytes(JSRuntime *rt, void *opaque, void *data, size_t size)
{
    WasmHeldBytes *held = opaque;

    if (!size) {
        wasm_free_buffer(rt, held->memory, held->data, 0);
        js_free_rt(rt, held);
    }
    return NULL;
}

/// Makes the memory larger by `pages` and gives the old number of pages, or -1. The ArrayBuffer over it is detached. If native code holds on to its
/// bytes and they cannot stay where they are, the memory goes on in a copy.
static int64_t wasm_grow_memory(JSContext *ctx, WasmMemory *memory, uint64_t pages)
{
    JSRuntime *rt = ctx->rt;
    uint64_t old = memory->size / WASM_PAGE, most = memory->has_maximum ? min_uint32(memory->maximum, WASM_MOST_PAGES) : WASM_MOST_PAGES;
    JSArrayBuffer *shown = JS_IsObject(WriteBarrier_get(&memory->buffer)) ? js_fields(JS_VALUE_GET_OBJ(WriteBarrier_get(&memory->buffer)), array_buffer) : NULL;
    bool follows = shown && !shown->detached && shown->pin_count == 0;
    WasmHeldBytes *held = NULL;
    size_t size;

    if (pages > most || old + pages > most)
        return -1;
    if (shown && !shown->detached && shown->pin_count > 0 && shown->realloc_func == wasm_free_buffer && memory->room > 0) {
        held = js_malloc_rt(rt, sizeof(*held));
        if (!held)
            return -1;
        *held = (WasmHeldBytes){ .memory = memory, .data = memory->data };
    }
    size = (old + pages) * WASM_PAGE;
    if (!wasm_make_room(rt, memory, size, most * WASM_PAGE, memory->room ? memory->owners - 1 - follows : 0)) {
        js_free_rt(rt, held);
        return -1;
    }
    memory->size = size;
    memory->has_grown |= pages != 0;
    if (shown) {
        JSValue buffer = WriteBarrier_take(rt, &memory->buffer);
        WriteBarrier_initialize(&memory->buffer, JS_UNDEFINED);
        if (follows && shown->data != wasm_nothing)
            shown->data = memory->data;
        if (held)
            shown->realloc_func = NULL;
        JS_DetachArrayBuffer(ctx, buffer);
        if (held) {
            shown->realloc_func = wasm_free_held_bytes;
            shown->opaque = held;
        }
        JS_FreeValue(ctx, buffer);
    }
    return old;
}

static size_t wasm_entry_size(const WasmTable *table)
{
    return table->type == WASM_FUNCREF ? sizeof(WasmFunc *) : sizeof(*table->u.values);
}

/// A function comes into a table, where a script finds it again without its object.
static void wasm_hold_entry(const WasmTable *table, WasmFunc *func)
{
    wasm_hold_func(table->object, func);
    if (!func->stays) {
        func->stays = true;
        if (func->object)
            js_edge_hold(func->in->ctx->rt, func->in->self, JS_MKPTR(JS_TAG_OBJECT, func->object));
    }
}

static void wasm_put_func(JSRuntime *rt, WasmTable *table, uint32_t i, WasmFunc *func)
{
    WasmFunc *old = table->u.funcs[i];

    if (func)
        wasm_hold_entry(table, func);
    table->u.funcs[i] = func;
    if (func)
        Heap_writeBarrierOwner(rt, table->object);
    if (old)
        wasm_drop_func(rt, old);
}

static void wasm_put_value(JSRuntime *rt, WasmTable *table, uint32_t i, JSValueConst value)
{
    WriteBarrier_set(rt, &table->u.values[i], table->object, value);
}

/// Gives a table more entries, all with one value (`func` or `value`, whatever its type wants). Gives the old number of them, or -1.
static int64_t wasm_grow_table(JSRuntime *rt, WasmTable *table, uint64_t more, WasmFunc *func, JSValueConst value)
{
    uint32_t old = table->count, count, most = table->has_maximum ? min_uint32(table->maximum, WASM_MOST_ENTRIES) : WASM_MOST_ENTRIES;
    void *entries;

    if (more > most || old + more > most)
        return -1;
    if (!more)
        return old;
    count = old + more;
    if (count > table->room) {
        uint32_t room = old ? min_uint32(count + old / 2, most) : count;
        entries = js_realloc_rt(rt, table->u.funcs, wasm_entry_size(table) * room);
        if (!entries) {
            room = count;
            entries = js_realloc_rt(rt, table->u.funcs, wasm_entry_size(table) * room);
        }
        if (!entries)
            return -1;
        table->u.funcs = entries;
        table->room = room;
    }
    for (uint32_t i = old; i < count; i++) {
        if (table->type == WASM_FUNCREF) {
            table->u.funcs[i] = func;
            if (func)
                wasm_hold_entry(table, func);
        } else {
            WriteBarrier_initialize(&table->u.values[i], value);
        }
    }
    table->count = count;
    Heap_writeBarrierOwner(rt, table->object);
    return old;
}

static int wasm_pay(WasmInstance *in, uint64_t size, uint32_t per)
{
    wasm_charge(in->ctx, size, per);
    return unlikely(js_count_has_run_out(in->ctx)) ? js_counter_is_out(in->ctx) : 0;
}

/// Whether `count` things from `at` on lie within `size`.
static inline bool wasm_fits(uint64_t at, uint64_t count, uint64_t size)
{
    return at <= size && count <= size - at;
}

static uint32_t wasm_size_of_elements(const WasmInstance *in, uint32_t index)
{
    return in->dropped[index] ? 0 : WASM_LIST(in->module, elements, WasmElements)[index].count;
}

/// Writes entries of a segment into a table. The caller has looked at the borders of the segment.
static int wasm_write_elements(WasmInstance *in, WasmTable *table, uint64_t to, const WasmElements *elements, uint64_t from, uint64_t count)
{
    const uint32_t *entries = WASM_LIST(in->module, entries, uint32_t) + elements->first + from;
    JSRuntime *rt = in->ctx->rt;

    if (!wasm_fits(to, count, table->count))
        return wasm_trap(in, WASM_OUT_OF_TABLE_BOUNDS);
    for (uint64_t i = 0; i < count; i++) {
        JSValueConst value = JS_NULL;
        WasmFunc *func = NULL;
        if (entries[i] != WASM_NONE) {
            if (entries[i] & WASM_ENTRY_IS_GLOBAL) {
                value = WriteBarrier_get(&((const WasmGlobal *)(uintptr_t)in->globals[entries[i] & ~WASM_ENTRY_IS_GLOBAL])->u.value);
                func = table->type == WASM_FUNCREF && !JS_IsNull(value) ? js_fields(JS_VALUE_GET_OBJ(value), opaque) : NULL;
            } else {
                func = wasm_func_of(in, entries[i]);
            }
        }
        if (table->type == WASM_FUNCREF)
            wasm_put_func(rt, table, to + i, func);
        else
            wasm_put_value(rt, table, to + i, value);
    }
    return wasm_pay(in, count, WASM_ENTRIES);
}

static int wasm_write_data(WasmInstance *in, uint64_t to, uint32_t index, uint64_t from, uint64_t count)
{
    const WasmData *data = &WASM_LIST(in->module, datas, WasmData)[index];
    uint32_t size = in->dropped[in->module->elements.count + index] ? 0 : data->bytes.size;

    if (!wasm_fits(from, count, size) || !wasm_fits(to, count, in->memory->size))
        return wasm_trap(in, WASM_OUT_OF_MEMORY_BOUNDS);
    if (count)
        memcpy(in->memory->data + to, WASM_LIST(in->module, bytes, uint8_t) + data->bytes.at + from, count);
    return wasm_pay(in, count, WASM_BYTES);
}

#define WORK(name) static int wasm_work_##name(WasmInstance *in, uint64_t *s, uint32_t b, uint64_t x)

WORK(memory_grow)
{
    s[0] = (uint32_t)wasm_grow_memory(in->ctx, in->memory, s[0]);
    return wasm_pay(in, in->memory->size, WASM_BYTES);
}

WORK(memory_fill)
{
    if (!wasm_fits(s[0], s[2], in->memory->size))
        return wasm_trap(in, WASM_OUT_OF_MEMORY_BOUNDS);
    memset(in->memory->data + s[0], (uint8_t)s[1], s[2]);
    return wasm_pay(in, s[2], WASM_BYTES);
}

WORK(memory_copy)
{
    if (!wasm_fits(s[0], s[2], in->memory->size) || !wasm_fits(s[1], s[2], in->memory->size))
        return wasm_trap(in, WASM_OUT_OF_MEMORY_BOUNDS);
    memmove(in->memory->data + s[0], in->memory->data + s[1], s[2]);
    return wasm_pay(in, s[2], WASM_BYTES);
}

WORK(memory_init)
{
    return wasm_write_data(in, s[0], x, s[1], s[2]);
}

WORK(data_drop)
{
    in->dropped[in->module->elements.count + x] = 1;
    return 0;
}

WORK(table_get)
{
    WasmTable *table = in->tables[b];

    if (s[0] >= table->count)
        return wasm_trap(in, WASM_OUT_OF_TABLE_BOUNDS);
    if (table->type == WASM_EXTERNREF)
        return wasm_hold(in->ctx, WriteBarrier_get(&table->u.values[s[0]]), &s[0]);
    WasmFunc *func = table->u.funcs[s[0]];
    s[0] = (uintptr_t)func;
    return wasm_keep(in, func);
}

static void wasm_put_slot(WasmInstance *in, WasmTable *table, uint32_t i, uint64_t slot)
{
    if (table->type == WASM_FUNCREF)
        wasm_put_func(in->ctx->rt, table, i, (WasmFunc *)(uintptr_t)slot);
    else
        wasm_put_value(in->ctx->rt, table, i, wasm_held(in->ctx->rt, slot));
}

WORK(table_set)
{
    WasmTable *table = in->tables[b];

    if (s[0] >= table->count)
        return wasm_trap(in, WASM_OUT_OF_TABLE_BOUNDS);
    wasm_put_slot(in, table, s[0], s[1]);
    return 0;
}

WORK(table_size)
{
    s[0] = in->tables[b]->count;
    return 0;
}

WORK(table_grow)
{
    WasmTable *table = in->tables[b];
    bool is_func = table->type == WASM_FUNCREF;

    s[0] = (uint32_t)wasm_grow_table(in->ctx->rt, table, s[1], is_func ? (WasmFunc *)(uintptr_t)s[0] : NULL,
                                     is_func ? JS_NULL : wasm_held(in->ctx->rt, s[0]));
    return wasm_pay(in, s[1], WASM_ENTRIES);
}

WORK(table_fill)
{
    WasmTable *table = in->tables[b];

    if (!wasm_fits(s[0], s[2], table->count))
        return wasm_trap(in, WASM_OUT_OF_TABLE_BOUNDS);
    for (uint64_t i = 0; i < s[2]; i++)
        wasm_put_slot(in, table, s[0] + i, s[1]);
    return wasm_pay(in, s[2], WASM_ENTRIES);
}

WORK(table_copy)
{
    WasmTable *to = in->tables[b], *from = in->tables[x];
    JSRuntime *rt = in->ctx->rt;

    if (!wasm_fits(s[0], s[2], to->count) || !wasm_fits(s[1], s[2], from->count))
        return wasm_trap(in, WASM_OUT_OF_TABLE_BOUNDS);
    for (uint64_t n = 0; n < s[2]; n++) {
        uint64_t i = s[0] <= s[1] ? n : s[2] - 1 - n;
        if (to->type == WASM_FUNCREF)
            wasm_put_func(rt, to, s[0] + i, from->u.funcs[s[1] + i]);
        else
            wasm_put_value(rt, to, s[0] + i, WriteBarrier_get(&from->u.values[s[1] + i]));
    }
    return wasm_pay(in, s[2], WASM_ENTRIES);
}

WORK(table_init)
{
    if (!wasm_fits(s[1], s[2], wasm_size_of_elements(in, x)))
        return wasm_trap(in, WASM_OUT_OF_TABLE_BOUNDS);
    return wasm_write_elements(in, in->tables[b], s[0], &WASM_LIST(in->module, elements, WasmElements)[x], s[1], s[2]);
}

WORK(elem_drop)
{
    in->dropped[x] = 1;
    return 0;
}

WORK(ref_func)
{
    WasmFunc *func = wasm_func_of(in, x);

    s[0] = (uintptr_t)func;
    return wasm_keep(in, func);
}

WORK(ref_get)
{
    const WasmGlobal *global = (const WasmGlobal *)(uintptr_t)in->globals[x];

    return wasm_from_js(in->ctx, in, global->type, WriteBarrier_get(&global->u.value), &s[0]);
}

WORK(ref_set)
{
    WasmGlobal *global = (WasmGlobal *)(uintptr_t)in->globals[x];
    JSValue value = wasm_to_js(in, global->type, s[0]);

    if (JS_IsException(value))
        return -1;
    WriteBarrier_setOwned(in->ctx->rt, &global->u.value, global->object, value);
    return 0;
}
#undef WORK

static int (*const wasm_works[WASM_WORK_COUNT])(WasmInstance *in, uint64_t *s, uint32_t b, uint64_t x) = {
#define X(name) wasm_work_##name,
    WASM_WORKS(X)
#undef X
};

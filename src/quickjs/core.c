#define JS_PRIVATE_ON_NON_EXTENSIBLE true
#if !defined(_WIN32)
#include "local_time.h"
#endif
#include "engine/quickjs.c"
#include "lokma.h"

_Static_assert(JS_ARENA_ALIGN == 8, "three bits of a heap pointer are free");

_Thread_local LkRuntime *lk_thread_runtime;
_Thread_local void (*lk_sampler)(JSContext *ctx, bool after_native);
_Thread_local void (*lk_collection_observer)(JSRuntime *rt, bool is_done);
_Thread_local void (*lk_addon_collection_observer)(JSRuntime *rt, bool is_done);

static __attribute__((noinline)) void lk_pool_grow(LkRuntime *runtime)
{
    runtime->capacity = runtime->capacity ? runtime->capacity * 2 : 256;
    runtime->pool = realloc(runtime->pool, runtime->capacity * sizeof(LkValue));
    if (!runtime->pool)
        abort();
}

static inline void lk_pool_push(LkRuntime *runtime, LkValue v)
{
    if (unlikely(runtime->length == runtime->capacity))
        lk_pool_grow(runtime);
    runtime->pool[runtime->length++] = v;
    if (runtime->length > runtime->high_water)
        runtime->high_water = runtime->length;
}

bool lk_quadratic_work_is_too_deep(JSRuntime *rt, uintptr_t *start)
{
    uintptr_t here = js_get_stack_pointer();
    if (!*start)
        *start = here;
    return js_check_stack_overflow(rt, 0) || (here < *start && *start - here > LK_STACK_FOR_QUADRATIC_WORK);
}

LkValue lk_own_runtime(LkRuntime *runtime, JSValue v)
{
    LkValue encoded = lk_peek(v);
    if (lk_is_heap(encoded)) {
        assert(runtime->depth > 0 && "a value was made with no open scope");
        lk_pool_push(runtime, encoded);
    }
    return encoded;
}

LkLook lk_look(JSContext *ctx, JSValueConst object, JSAtom atom, JSValue *value)
{
    const JSObject *end = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT]);
    JSObject *p = JS_VALUE_GET_OBJ(object);
    do {
        if (unlikely(p->is_exotic))
            return LK_LOOK_ASK;
        JSProperty *property;
        JSShapeProperty *found = find_own_property(&property, p, atom);
        if (found) {
            if (unlikely(found->flags & JS_PROP_TMASK))
                return LK_LOOK_ASK;
            *value = js_dup(property->u.value);
            return LK_LOOK_FOUND;
        }
        p = p->shape->proto;
    } while (p && p != end);
    return LK_LOOK_ABSENT;
}

__attribute__((noinline)) LkValue lk_own_again(LkRuntime *runtime, LkValue v)
{
    if (lk_is_heap(v)) {
        assert(runtime->depth > 0 && "a value was made with no open scope");
        void *p = (void *)(uintptr_t)(v & ~LK_KIND_MASK);
        JS_REF_COUNT_INC(p);
        lk_pool_push(runtime, v);
    }
    return v;
}

static void lk_pool_drain(LkRuntime *runtime, size_t mark)
{
    JSRuntime *rt = runtime->rt;
    while (runtime->length > mark) {
        LkValue v = runtime->pool[--runtime->length];
        void *p = (void *)(uintptr_t)(v & ~LK_KIND_MASK);
        if (JS_REF_COUNT_DEC(p) <= 0)
            js_free_value_rt(rt, lk_decode(v));
    }
}

static void lk_instance_destroy(LkRuntime *runtime, LkInstance *instance)
{
    if (instance->class_info->finalize)
        instance->class_info->finalize(instance->native);
    js_free_rt(runtime->rt, instance);
}

static void lk_settle(LkRuntime *runtime, size_t mark)
{
    lk_pool_drain(runtime, mark);
    if (runtime->settling)
        return;
    runtime->settling = true;
    while (runtime->dead) {
        LkInstance *instance = runtime->dead;
        runtime->dead = instance->next_dead;
        runtime->ending = instance;
        lk_instance_destroy(runtime, instance);
        runtime->ending = NULL;
        lk_pool_drain(runtime, mark);
    }
    runtime->settling = false;
}

static no_inline void lk_forget_text(LkRuntime *runtime)
{
    LkStringImpl *impl = runtime->text_impl;
    if (!impl)
        return;
    runtime->text_impl = NULL;
    JS_FreeValueRT(runtime->rt, JS_MKPTR(JS_TAG_STRING, runtime->text));
    lk_impl_deref(impl);
}

static no_inline void lk_take_lent_texts_back(LkRuntime *runtime)
{
    for (size_t index = 0; index < 2; index++) {
        if (runtime->lent[index])
            JS_FreeValueRT(runtime->rt, JS_MKPTR(JS_TAG_STRING, runtime->lent[index]));
        runtime->lent[index] = NULL;
    }
}

size_t lk_scope_open(LkRuntime *runtime)
{
    runtime->depth++;
    return runtime->length;
}

void lk_scope_close(LkRuntime *runtime, size_t mark)
{
    if (runtime->length > mark)
        lk_pool_drain(runtime, mark);
    if (runtime->depth == 1 && unlikely(runtime->dead != NULL))
        lk_settle(runtime, mark);
    if (unlikely(runtime->text_impl != NULL) && runtime->depth == 1)
        lk_forget_text(runtime);
    if (unlikely(runtime->lent[0] != NULL) && runtime->depth == 1)
        lk_take_lent_texts_back(runtime);
    runtime->depth--;
}

LkValue lk_scope_escape(LkRuntime *runtime, size_t mark, LkValue result)
{
    JSValue kept = lk_dup(result);
    lk_pool_drain(runtime, mark);
    LkValue moved = lk_peek(kept);
    if (lk_is_heap(moved))
        lk_pool_push(runtime, moved);
    return moved;
}

void lk_release(LkRuntime *runtime, LkValue v)
{
    if (!lk_is_heap(v))
        return;
    if (runtime->depth > 0)
        lk_pool_push(runtime, v);
    else
        JS_FreeValueRT(runtime->rt, lk_decode(v));
}

static void lk_states_mark(JSRuntime *rt, LkStateSlot *slots, JS_MarkFunc *mark)
{
    for (int i = 0; i < LK_UNIT_COUNT; i++)
        if (slots[i].state && slots[i].ops->mark)
            slots[i].ops->mark(rt, slots[i].state, mark);
}

static void lk_states_release(JSRuntime *rt, LkStateSlot *slots)
{
    for (int i = 0; i < LK_UNIT_COUNT; i++)
        if (slots[i].state && slots[i].ops->release)
            slots[i].ops->release(rt, slots[i].state);
}

static void lk_states_destroy(JSRuntime *rt, LkStateSlot *slots)
{
    for (int i = 0; i < LK_UNIT_COUNT; i++) {
        void *state = slots[i].state;
        slots[i].state = NULL;
        if (!state)
            continue;
        if (slots[i].ops->destroy)
            slots[i].ops->destroy(rt, state);
        free(state);
    }
}

static void lk_realm_finalizer(JSRuntime *rt, JSValueConst v)
{
    LkContext *context = JS_GetOpaque(v, lk_runtime_of(rt)->realm_class);
    if (!context)
        return;
    lk_states_release(rt, context->states);
    lk_states_destroy(rt, context->states);
    JSContext *host = context->host_ctx;
    free(context);
    if (host)
        JS_FreeContext(host);
}

static void lk_realm_mark(JSRuntime *rt, JSValueConst v, JS_MarkFunc *mark)
{
    LkContext *context = JS_GetOpaque(v, lk_runtime_of(rt)->realm_class);
    if (!context)
        return;
    lk_states_mark(rt, context->states, mark);
    if (context->host_ctx)
        mark(rt, &context->host_ctx->header);
}

static void *lk_state_get(LkStateSlot *slot, const LkStateOps *ops)
{
    if (!slot->state) {
        slot->state = calloc(1, ops->size);
        if (!slot->state)
            abort();
        slot->ops = ops;
    }
    assert(slot->ops == ops);
    return slot->state;
}

void *lk_state(JSContext *ctx, LkUnit unit, const LkStateOps *ops)
{
    LkContext *context = lk_context(ctx);
    if (context->host && unit != LK_UNIT_MODULE && unit != LK_UNIT_MODULE_GRAPH)
        context = context->host;
    return lk_state_get(&context->states[unit], ops);
}

void *lk_runtime_state(JSRuntime *rt, LkUnit unit, const LkStateOps *ops)
{
    return lk_state_get(&lk_runtime_of(rt)->states[unit], ops);
}

typedef struct LkHostFunctionData {
    LkHostFunction *function;
    JSContext *realm;
    void *data;
    bool carries_data;
    bool is_anonymous_in_stacks;
} LkHostFunctionData;

bool lk_after_call_add(LkRuntime *runtime, LkAfterCall *work)
{
    JSRuntime *rt = runtime->rt;
    const JSStackFrame *frame = rt->current_stack_frame;
    if (!frame || rt->gc_phase == JS_GC_PHASE_REMOVE_CYCLES || !JS_IsObject(frame->cur_func)
        || JS_VALUE_GET_OBJ(frame->cur_func)->class_id < JS_CLASS_INIT_COUNT)
        return false;
    work->next = runtime->after_call;
    work->frame = frame;
    runtime->after_call = work;
    return true;
}

typedef struct LkPending {
    JSValue exception;
    JSValue async_context;
} LkPending;

static LkPending lk_pending_take(JSRuntime *rt)
{
    LkPending pending = { rt->current_exception, rt->exception_async_context };
    rt->current_exception = JS_UNINITIALIZED;
    rt->exception_async_context = JS_UNDEFINED;
    return pending;
}

static void lk_pending_free(JSRuntime *rt, LkPending pending)
{
    JS_FreeValueRT(rt, pending.exception);
    JS_FreeValueRT(rt, pending.async_context);
}

no_inline bool lk_after_call_run(JSContext *ctx, const JSStackFrame *frame)
{
    LkRuntime *runtime = lk_runtime(ctx);
    LkAfterCall *first = NULL;
    while (runtime->after_call && runtime->after_call->frame == frame) {
        LkAfterCall *work = runtime->after_call;
        runtime->after_call = work->next;
        work->next = first;
        first = work;
    }
    JSRuntime *rt = ctx->rt;
    if (!first)
        return JS_IsUninitialized(rt->current_exception);
    LkPending kept = lk_pending_take(rt);
    while (first) {
        LkAfterCall *work = first;
        first = work->next;
        work->run(ctx, work);
        LkPending thrown = lk_pending_take(rt);
        if (JS_IsUninitialized(kept.exception)) {
            LkPending none = kept;
            kept = thrown;
            thrown = none;
        }
        lk_pending_free(rt, thrown);
    }
    rt->current_exception = kept.exception;
    rt->exception_async_context = kept.async_context;
    return JS_IsUninitialized(kept.exception);
}

static JSValue lk_call_native(JSContext *realm, LkHostFunction *function, JSValueConst callee, JSValueConst this_val, int argc, JSValueConst *argv, int flags)
{
    LkRuntime *runtime = lk_runtime(realm);
    if (js_check_native_recursion(realm->rt, 0))
        return JS_ThrowStackOverflow(realm);
    LkValue inline_arguments[8];
    LkValue *arguments = argc <= 8 ? inline_arguments : js_malloc(realm, sizeof(LkValue) * argc);
    if (!arguments)
        return JS_EXCEPTION;
    for (int i = 0; i < argc; i++)
        arguments[i] = lk_peek_object(argv[i]);
    bool constructing = flags & JS_CALL_FLAG_CONSTRUCTOR;
    LkCallFrame frame = {
        .ctx = realm,
        .callee = lk_peek_object(callee),
        .this_value = constructing ? LK_UNDEFINED : lk_peek_object(this_val),
        .new_target = constructing ? lk_peek_object(this_val) : LK_UNDEFINED,
        .argc = argc,
        .argv = arguments,
    };
    size_t mark = lk_scope_open(runtime);
    JSStackFrame stack_frame = { .prev_frame = realm->rt->current_stack_frame, .cur_func = unsafe_unconst(callee), .is_constructor = constructing };
    if (unlikely(lk_sampler))
        lk_sampler(realm, false);
    realm->rt->current_stack_frame = &stack_frame;
    LkValue returned = function(realm, &frame);
    if (unlikely(lk_sampler))
        lk_sampler(realm, true);
    JSValue result;
    if (likely(runtime->length > mark && runtime->pool[runtime->length - 1] == returned)) {
        runtime->length--;
        result = lk_decode(returned);
    } else {
        result = returned == LK_EMPTY && !JS_HasException(realm) ? JS_UNDEFINED : lk_dup(returned);
    }
    if (runtime->length > mark)
        lk_pool_drain(runtime, mark);
    if (unlikely(runtime->dead != NULL))
        lk_settle(runtime, mark);
    realm->rt->current_stack_frame = stack_frame.prev_frame;
    runtime->depth--;
    if (arguments != inline_arguments)
        js_free(realm, arguments);
    if (unlikely(runtime->after_call != NULL) && !lk_after_call_run(realm, &stack_frame)) {
        JS_FreeValue(realm, result);
        return JS_EXCEPTION;
    }
    if (unlikely(realm->interrupt_counter <= 0) && __js_poll_interrupts(realm)) {
        JS_FreeValue(realm, result);
        return JS_EXCEPTION;
    }
    return result;
}

static JSValue lk_host_function_call(JSContext *ctx, JSValueConst callee, JSValueConst this_val, int argc, JSValueConst *argv, int flags)
{
    LkHostFunctionData *data = JS_VALUE_GET_OBJ(callee)->u.opaque;
    return lk_call_native(data->realm, data->function, callee, this_val, argc, argv, flags);
}

static void lk_host_function_finalizer(JSRuntime *rt, JSValueConst v)
{
    LkHostFunctionData *data = JS_GetOpaque(v, lk_runtime_of(rt)->host_function_class);
    if (!data)
        return;
    JS_FreeContext(data->realm);
    js_free_rt(rt, data);
}

static void lk_host_function_mark(JSRuntime *rt, JSValueConst v, JS_MarkFunc *mark)
{
    LkHostFunctionData *data = JS_GetOpaque(v, lk_runtime_of(rt)->host_function_class);
    if (data)
        mark(rt, &data->realm->header);
}

JSValue lk_new_host_function(JSContext *ctx, const char *name, int length, LkHostFunction *function, bool constructor)
{
    JSValue object = JS_NewObjectProtoClass(ctx, ctx->function_proto, lk_runtime(ctx)->host_function_class);
    if (JS_IsException(object))
        return object;
    LkHostFunctionData *data = js_malloc(ctx, sizeof(*data));
    if (!data) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    data->function = function;
    data->realm = JS_DupContext(ctx);
    data->data = NULL;
    data->carries_data = false;
    data->is_anonymous_in_stacks = false;
    JS_SetOpaque(object, data);
    JSValue text = JS_NewString(ctx, name);
    if (JS_IsException(text) || JS_DefinePropertyValue(ctx, object, JS_ATOM_length, JS_NewInt32(ctx, length), JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, text);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    if (JS_DefinePropertyValue(ctx, object, JS_ATOM_name, text, JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    if (constructor)
        JS_SetConstructorBit(ctx, object, true);
    return object;
}

static LkValue lk_invoke(JSContext *ctx, LkValue function, LkValue this_value, uint32_t argc, const LkValue *argv, bool constructing)
{
    JSValue inline_arguments[8];
    JSValue *arguments = argc <= 8 ? inline_arguments : js_malloc(ctx, sizeof(JSValue) * argc);
    if (!arguments)
        return LK_EMPTY;
    for (uint32_t i = 0; i < argc; i++)
        arguments[i] = lk_decode(argv[i]);
    JSValue result = constructing ? JS_CallConstructor(ctx, lk_decode(function), argc, vc(arguments))
                                  : JS_Call(ctx, lk_decode(function), lk_decode(this_value), argc, vc(arguments));
    if (arguments != inline_arguments)
        js_free(ctx, arguments);
    return lk_own(ctx, result);
}

LkValue lk_call(JSContext *ctx, LkValue function, LkValue this_value, uint32_t argc, const LkValue *argv)
{
    return lk_invoke(ctx, function, this_value, argc, argv, false);
}

LkValue lk_construct(JSContext *ctx, LkValue function, uint32_t argc, const LkValue *argv)
{
    return lk_invoke(ctx, function, LK_UNDEFINED, argc, argv, true);
}

static LkInstance *lk_any_instance(JSValueConst v)
{
    JSClassID id;
    return JS_GetAnyOpaque(v, &id);
}

static void lk_instance_finalizer(JSRuntime *rt, JSValueConst v)
{
    LkInstance *instance = lk_any_instance(v);
    if (!instance)
        return;
    LkRuntime *runtime = lk_runtime_of(rt);
    instance->died_as = instance->wrapper;
    instance->wrapper = LK_EMPTY;
    for (uint32_t i = 0; i < instance->class_info->slots; i++)
        JS_FreeValueRT(rt, instance->slots[i]);
    instance->next_dead = runtime->dead;
    runtime->dead = instance;
}

static void lk_instance_mark(JSRuntime *rt, JSValueConst v, JS_MarkFunc *mark)
{
    LkInstance *instance = lk_any_instance(v);
    if (!instance)
        return;
    for (uint32_t i = 0; i < instance->class_info->slots; i++)
        JS_MarkValue(rt, instance->slots[i], mark);
}

const LkClass *lk_class_register(JSRuntime *rt, const char *name, uint32_t slots, LkFinalizeNative *finalize)
{
    LkRuntime *runtime = lk_runtime_of(rt);
    LkClass *class_info = calloc(1, sizeof(*class_info));
    if (!class_info)
        abort();
    class_info->slots = slots;
    class_info->finalize = finalize;
    JS_NewClassID(rt, &class_info->id);
    JSClassDef definition = { .class_name = name, .finalizer = lk_instance_finalizer, .gc_mark = lk_instance_mark };
    if (JS_NewClass(rt, class_info->id, &definition) < 0)
        abort();
    class_info->next = runtime->classes;
    runtime->classes = class_info;
    return class_info;
}

JSValue lk_instance_create(JSContext *ctx, const LkClass *class_info, JSValueConst prototype, void *native)
{
    LkInstance *instance = js_mallocz(ctx, sizeof(*instance) + sizeof(JSValue) * class_info->slots);
    if (!instance)
        return JS_EXCEPTION;
    instance->native = native;
    instance->class_info = class_info;
    for (uint32_t i = 0; i < class_info->slots; i++)
        instance->slots[i] = JS_UNDEFINED;
    JSValue object = JS_NewObjectProtoClass(ctx, prototype, class_info->id);
    if (JS_IsException(object)) {
        js_free(ctx, instance);
        return object;
    }
    JS_SetOpaque(object, instance);
    instance->wrapper = lk_peek(object);
    return object;
}

LkInstance *lk_instance_of(JSValueConst v, const LkClass *class_info)
{
    return JS_GetOpaque(v, class_info->id);
}

JSValue lk_instance_wrapper(LkInstance *instance)
{
    return instance->wrapper ? lk_dup(instance->wrapper) : JS_UNDEFINED;
}

void lk_instance_set_slot(LkRuntime *runtime, LkInstance *instance, uint32_t index, JSValue v)
{
    LkValue previous = lk_peek(instance->slots[index]);
    instance->slots[index] = v;
    lk_release(runtime, previous);
}

JSValue lk_new_latin1(JSContext *ctx, const uint8_t *characters, size_t length)
{
    if (length > JS_STRING_LEN_MAX)
        return JS_ThrowStringTooLong(ctx);
    if (!length)
        return js_empty_string(ctx->rt);
    return js_new_string8_len(ctx, (const char *)characters, length);
}

JSValue lk_new_utf16(JSContext *ctx, const uint16_t *characters, size_t length)
{
    if (length > JS_STRING_LEN_MAX)
        return JS_ThrowStringTooLong(ctx);
    uint16_t bits = 0;
    for (size_t i = 0; i < length; i++)
        bits |= characters[i];
    if (bits > 0xff)
        return JS_NewStringUTF16(ctx, characters, length);
    JSString *string = js_alloc_string(ctx, length, 0);
    if (!string)
        return JS_EXCEPTION;
    for (size_t i = 0; i < length; i++)
        str8(string)[i] = characters[i];
    str8(string)[length] = 0;
    return JS_MKPTR(JS_TAG_STRING, string);
}

JSValue lk_widen(JSContext *ctx, JSValue text)
{
    if (JS_VALUE_GET_TAG(text) != JS_TAG_STRING || JS_VALUE_GET_STRING(text)->is_wide_char)
        return text;
    JSString *narrow = JS_VALUE_GET_STRING(text);
    JSString *string = js_alloc_string(ctx, narrow->len, 1);
    if (string)
        for (uint32_t i = 0; i < narrow->len; i++)
            str16(string)[i] = str8(narrow)[i];
    JS_FreeValue(ctx, text);
    return string ? JS_MKPTR(JS_TAG_STRING, string) : JS_EXCEPTION;
}

LkValue lk_text_of_latin1(JSContext *ctx, const uint8_t *bytes, size_t length)
{
    return lk_own(ctx, lk_new_latin1(ctx, bytes, length));
}

size_t lk_utf8_decode(const uint8_t *bytes, size_t length, uint16_t *units, size_t capacity)
{
    size_t count = 0;
    size_t at = 0;
    while (at < length) {
        uint32_t point = bytes[at++];
        if (point >= 0x80) {
            int needed = 0;
            uint8_t low = 0x80;
            uint8_t high = 0xbf;
            if (point >= 0xc2 && point <= 0xdf) {
                needed = 1;
                point &= 0x1f;
            } else if (point >= 0xe0 && point <= 0xef) {
                needed = 2;
                low = point == 0xe0 ? 0xa0 : 0x80;
                high = point == 0xed ? 0x9f : 0xbf;
                point &= 0x0f;
            } else if (point >= 0xf0 && point <= 0xf4) {
                needed = 3;
                low = point == 0xf0 ? 0x90 : 0x80;
                high = point == 0xf4 ? 0x8f : 0xbf;
                point &= 0x07;
            } else {
                point = 0xfffd;
            }
            for (; needed; needed--) {
                if (at == length || bytes[at] < low || bytes[at] > high) {
                    point = 0xfffd;
                    break;
                }
                point = point << 6 | (bytes[at++] & 0x3f);
                low = 0x80;
                high = 0xbf;
            }
        }
        size_t width = point > 0xffff ? 2 : 1;
        if (units) {
            if (width > capacity - count)
                break;
            if (width == 2) {
                units[count] = get_hi_surrogate(point);
                units[count + 1] = get_lo_surrogate(point);
            } else {
                units[count] = point;
            }
        }
        count += width;
    }
    if (units) {
        while (count < capacity)
            units[count++] = 0xfffd;
    }
    return count;
}

JSValue lk_new_utf8(JSContext *ctx, const char *bytes, size_t length)
{
    size_t ascii = 0;
    while (ascii < length && !(bytes[ascii] & 0x80))
        ascii++;
    if (ascii == length)
        return length ? lk_new_latin1(ctx, (const uint8_t *)bytes, length) : js_empty_string(ctx->rt);
    size_t count = lk_utf8_decode((const uint8_t *)bytes, length, NULL, 0);
    uint16_t *units = js_malloc(ctx, count * 2);
    if (!units)
        return JS_EXCEPTION;
    lk_utf8_decode((const uint8_t *)bytes, length, units, count);
    JSValue string = lk_new_utf16(ctx, units, count);
    js_free(ctx, units);
    return string;
}

bool lk_view(JSContext *ctx, JSValueConst v, LkStringView *view)
{
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING_ROPE)
        v = lk_decode(lk_own(ctx, js_linearize_string_rope(ctx, v)));
    if (JS_VALUE_GET_TAG(v) != JS_TAG_STRING)
        return false;
    JSString *string = JS_VALUE_GET_STRING(v);
    view->characters = strv(string);
    view->length = string->len;
    view->is_16_bit = string->is_wide_char;
    return true;
}

LkStringImpl *lk_impl_create(const void *characters, size_t length, bool is_16_bit)
{
    size_t bytes = is_16_bit ? length * 2 : length;
    LkStringImpl *impl = malloc(sizeof(*impl) + bytes);
    if (!impl)
        return NULL;
    atomic_init(&impl->ref_count, LK_IMPL_REF);
    impl->length = length;
    impl->characters = impl + 1;
    atomic_init(&impl->hash_and_flags, LK_IMPL_INTERNAL | (is_16_bit ? 0 : LK_IMPL_8_BIT));
    if (characters && bytes)
        memcpy(impl + 1, characters, bytes);
    return impl;
}

void lk_impl_ref(LkStringImpl *impl)
{
    if (!(atomic_load_explicit(&impl->ref_count, memory_order_relaxed) & LK_IMPL_STATIC))
        atomic_fetch_add_explicit(&impl->ref_count, LK_IMPL_REF, memory_order_relaxed);
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl);

void BunString__wipe(const BunString *string)
{
    if (string->tag != LK_BUN_STRING_IMPL)
        return;
    const LkStringImpl *impl = string->impl.wtf;
    uint32_t flags = atomic_load_explicit(&impl->hash_and_flags, memory_order_relaxed);
    if (atomic_load_explicit(&impl->ref_count, memory_order_relaxed) != LK_IMPL_REF || (flags & (LK_IMPL_OWNERSHIP | LK_IMPL_ATOM)) != LK_IMPL_INTERNAL)
        return;
    void *characters = (void *)impl->characters;
    memset(characters, 0, flags & LK_IMPL_8_BIT ? impl->length : (size_t)impl->length * 2);
    __asm__ volatile("" : : "r"(characters) : "memory");
}

void lk_impl_deref(LkStringImpl *impl)
{
    if (atomic_load_explicit(&impl->ref_count, memory_order_relaxed) & LK_IMPL_STATIC)
        return;
    if (atomic_fetch_sub_explicit(&impl->ref_count, LK_IMPL_REF, memory_order_acq_rel) == LK_IMPL_REF)
        Bun__WTFStringImpl__destroy(impl);
}

JSValue lk_from_slice(JSContext *ctx, EncodedSlice slice)
{
    uintptr_t bits = (uintptr_t)slice.ptr;
    const void *characters = (const void *)(bits & LK_SLICE_POINTER);
    if (bits & LK_SLICE_UTF16)
        return lk_new_utf16(ctx, characters, slice.len);
    if (bits & LK_SLICE_UTF8)
        return lk_new_utf8(ctx, characters, slice.len);
    return lk_new_latin1(ctx, characters, slice.len);
}

JSValue lk_from_bun(JSContext *ctx, const BunString *string)
{
    switch (string->tag) {
    case LK_BUN_STRING_IMPL: {
        const LkStringImpl *impl = string->impl.wtf;
        bool is_8_bit = atomic_load_explicit(&impl->hash_and_flags, memory_order_relaxed) & LK_IMPL_8_BIT;
        return is_8_bit ? lk_new_latin1(ctx, impl->characters, impl->length) : lk_new_utf16(ctx, impl->characters, impl->length);
    }
    case LK_BUN_STRING_SLICE:
    case LK_BUN_STRING_STATIC:
        return lk_from_slice(ctx, string->impl.encoded);
    default:
        return lk_new_latin1(ctx, (const uint8_t *)"", 0);
    }
}

BunString lk_to_bun(JSContext *ctx, JSValueConst v)
{
    JSValue text = JS_ToString(ctx, v);
    if (JS_IsException(text))
        return (BunString){ .tag = LK_BUN_STRING_DEAD };
    LkValue owned = lk_own(ctx, text);
    if (JS_VALUE_GET_TAG(text) == JS_TAG_STRING_ROPE)
        owned = lk_own(ctx, js_linearize_string_rope(ctx, text));
    if (owned == LK_EMPTY)
        return (BunString){ .tag = LK_BUN_STRING_DEAD };
    if (JS_VALUE_GET_STRING(lk_decode(owned))->len == 0)
        return (BunString){ .tag = LK_BUN_STRING_EMPTY };
    LkStringImpl *impl = lk_impl_of(lk_decode(owned));
    if (!impl)
        return (BunString){ .tag = LK_BUN_STRING_OUT_OF_MEMORY };
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = impl };
}

static void lk_register_internal_class(LkRuntime *runtime, JSClassID *id, const JSClassDef *definition)
{
    JS_NewClassID(runtime->rt, id);
    if (JS_NewClass(runtime->rt, *id, definition) < 0)
        abort();
}

no_inline JSValue lk_new_external_string(JSContext *ctx, void *characters, size_t length, bool is_16_bit,
    void (*release)(JSRuntime *rt, void *characters, void *opaque), void *opaque)
{
    if (length > JS_STRING_LEN_MAX)
        return JS_ThrowRangeError(ctx, "invalid string length");
    JSString *string = js_alloc_string_rt(ctx->rt, sizeof(JSStringExternal) - 1, 0);
    if (!string)
        return JS_ThrowOutOfMemory(ctx);
    string->kind = JS_STRING_KIND_EXTERNAL;
    string->is_wide_char = is_16_bit;
    string->len = length;
    *(JSStringExternal *)&string[1] = (JSStringExternal){ characters, release, opaque };
    return JS_MKPTR(JS_TAG_STRING, string);
}

/// The sizes in bytes between which the last text that native code asked for is kept.
enum {
    LK_LONG_TEXT = 64 << 10,
    LK_LONGEST_KEPT_TEXT = 16 << 20,
};

/// Characters of somebody else that the engine and native code have together. One string of the engine is one reference,
/// and so is one string of native code.
typedef struct LkSharedText {
    _Atomic(uint32_t) references;
    void (*release)(void *characters, void *opaque);
    void *opaque;
} LkSharedText;

static void lk_shared_text_release(void *context, void *characters, size_t length)
{
    LkSharedText *text = context;
    if (atomic_fetch_sub_explicit(&text->references, 1, memory_order_acq_rel) != 1)
        return;
    text->release(characters, text->opaque);
    free(text);
}

static void lk_shared_string_release(JSRuntime *rt, void *characters, void *opaque)
{
    lk_shared_text_release(opaque, characters, 0);
}

no_inline JSValue lk_new_shared_string(JSContext *ctx, void *characters, size_t length, bool is_16_bit,
    void (*release)(void *characters, void *opaque), void *opaque)
{
    LkSharedText *text = malloc(sizeof(*text));
    if (!text)
        return JS_ThrowOutOfMemory(ctx);
    *text = (LkSharedText){ .references = 1, .release = release, .opaque = opaque };
    JSValue string = lk_new_external_string(ctx, characters, length, is_16_bit, lk_shared_string_release, text);
    if (JS_IsException(string))
        free(text);
    return string;
}

static no_inline LkStringImpl *lk_impl_of_shared(const JSString *string, const JSStringExternal *external)
{
    StringImplOwner *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    LkSharedText *text = external->opaque;
    atomic_fetch_add_explicit(&text->references, 1, memory_order_relaxed);
    atomic_init(&owner->impl.ref_count, LK_IMPL_REF);
    owner->impl.length = string->len;
    owner->impl.characters = external->characters;
    atomic_init(&owner->impl.hash_and_flags, LK_IMPL_EXTERNAL | (string->is_wide_char ? 0 : LK_IMPL_8_BIT));
    owner->owner.external.context = text;
    owner->owner.external.release = lk_shared_text_release;
    return &owner->impl;
}

bool lk_impl_is_shared(const LkStringImpl *impl)
{
    uint32_t flags = atomic_load_explicit(&((LkStringImpl *)impl)->hash_and_flags, memory_order_relaxed);
    return (flags & LK_IMPL_OWNERSHIP) == LK_IMPL_EXTERNAL
        && ((const StringImplOwner *)impl)->owner.external.release == lk_shared_text_release;
}

void lk_lend_text(JSContext *ctx, JSValueConst text)
{
    LkRuntime *runtime = lk_runtime(ctx);
    JSString *string = JS_VALUE_GET_STRING(text);
    if (likely(((size_t)string->len << string->is_wide_char) < LK_LONG_TEXT) || string->kind == JS_STRING_KIND_SLICE
        || !runtime->depth || runtime->lent[0] == string)
        return;
    if (runtime->lent[1])
        JS_FreeValue(ctx, JS_MKPTR(JS_TAG_STRING, runtime->lent[1]));
    runtime->lent[1] = runtime->lent[0];
    runtime->lent[0] = string;
    js_dup(text);
}

LkStringImpl *lk_impl_of(JSValueConst text)
{
    JSString *string = JS_VALUE_GET_STRING(text);
    if (unlikely(string->kind == JS_STRING_KIND_EXTERNAL)) {
        const JSStringExternal *external = (const JSStringExternal *)&string[1];
        if (external->release == lk_shared_string_release)
            return lk_impl_of_shared(string, external);
    }
    size_t bytes = (size_t)string->len << string->is_wide_char;
    LkRuntime *runtime = lk_thread_runtime;
    if (likely(bytes < LK_LONG_TEXT) || bytes > LK_LONGEST_KEPT_TEXT || !runtime || !runtime->depth)
        return lk_impl_create(strv(string), string->len, string->is_wide_char);
    if (runtime->text_impl && runtime->text == string) {
        lk_impl_ref(runtime->text_impl);
        return runtime->text_impl;
    }
    LkStringImpl *impl = lk_impl_create(strv(string), string->len, string->is_wide_char);
    if (!impl)
        return NULL;
    lk_forget_text(runtime);
    lk_impl_ref(impl);
    runtime->text = string;
    js_dup(text);
    runtime->text_impl = impl;
    return impl;
}

/// Memory of somebody else that has become a shared buffer. The first record of an address counts the references for all
/// of them, and each has a function of its own to run when there are none.
typedef struct LkForeignMemory {
    struct LkForeignMemory *next;
    void *bytes;
    size_t references;
    void (*release)(void *bytes, void *hint);
    void *hint;
} LkForeignMemory;

static js_mutex_t lk_foreign_mutex;
static js_once_t lk_foreign_once = JS_ONCE_INIT;
static LkForeignMemory *lk_foreign;
static _Atomic(size_t) lk_foreign_count;

static void lk_foreign_init(void)
{
    js_mutex_init(&lk_foreign_mutex);
}

static void lk_foreign_lock(void)
{
    js_once(&lk_foreign_once, lk_foreign_init);
    js_mutex_lock(&lk_foreign_mutex);
}

/// The pointer to the first record of `bytes`, which is null if there is none. The lock is held.
static LkForeignMemory **lk_foreign_find(const void *bytes)
{
    LkForeignMemory **link = &lk_foreign;
    while (*link && (*link)->bytes != bytes)
        link = &(*link)->next;
    return link;
}

bool lk_shared_adopt(void *bytes, void (*release)(void *bytes, void *hint), void *hint)
{
    LkForeignMemory *record = malloc(sizeof(*record));
    if (!record)
        return false;
    *record = (LkForeignMemory){ .bytes = bytes, .release = release, .hint = hint };
    lk_foreign_lock();
    LkForeignMemory **end = &lk_foreign;
    while (*end)
        end = &(*end)->next;
    *end = record;
    (*lk_foreign_find(bytes))->references++;
    atomic_fetch_add(&lk_foreign_count, 1);
    js_mutex_unlock(&lk_foreign_mutex);
    return true;
}

void lk_shared_disown(void *bytes, void (*release)(void *bytes, void *hint), void *hint)
{
    lk_foreign_lock();
    LkForeignMemory *found = NULL;
    for (LkForeignMemory *record = lk_foreign; record; record = record->next)
        if (record->bytes == bytes && record->release == release && record->hint == hint)
            found = record;
    if (found)
        found->release = NULL;
    js_mutex_unlock(&lk_foreign_mutex);
    lk_shared_release(bytes);
}

/// Changes the count of `bytes` if they are memory of somebody else, and runs their functions when it gets to zero.
static bool lk_foreign_count_reference(void *bytes, bool is_new)
{
    if (!atomic_load(&lk_foreign_count))
        return false;
    lk_foreign_lock();
    LkForeignMemory *first = *lk_foreign_find(bytes), *gone = NULL;
    if (first) {
        if (is_new) {
            first->references++;
        } else if (!--first->references) {
            LkForeignMemory **end = &gone, **link;
            while (*(link = lk_foreign_find(bytes))) {
                LkForeignMemory *record = *link;
                *link = record->next;
                record->next = NULL;
                *end = record;
                end = &record->next;
                atomic_fetch_sub(&lk_foreign_count, 1);
            }
        }
    }
    js_mutex_unlock(&lk_foreign_mutex);
    while (gone) {
        LkForeignMemory *record = gone;
        gone = record->next;
        if (record->release)
            record->release(record->bytes, record->hint);
        free(record);
    }
    return first != NULL;
}

typedef struct LkSharedHeader {
    _Alignas(16) _Atomic(size_t) ref_count;
} LkSharedHeader;

void *lk_shared_alloc(size_t size)
{
    if (size > SIZE_MAX - sizeof(LkSharedHeader))
        return NULL;
    LkSharedHeader *header = calloc(1, sizeof(*header) + size);
    if (!header)
        return NULL;
    atomic_init(&header->ref_count, 1);
    return header + 1;
}

void lk_shared_retain(void *bytes)
{
    if (lk_foreign_count_reference(bytes, true))
        return;
    LkSharedHeader *header = (LkSharedHeader *)bytes - 1;
    atomic_fetch_add_explicit(&header->ref_count, 1, memory_order_relaxed);
}

void lk_shared_release(void *bytes)
{
    if (lk_foreign_count_reference(bytes, false))
        return;
    LkSharedHeader *header = (LkSharedHeader *)bytes - 1;
    if (atomic_fetch_sub_explicit(&header->ref_count, 1, memory_order_acq_rel) == 1)
        free(header);
}

static void *lk_engine_shared_alloc(void *opaque, size_t size)
{
    void *bytes = lk_shared_alloc(size);
    if (!bytes) {
        JSRuntime *rt = opaque;
        JS_ThrowRangeError(list_entry(rt->context_list.next, JSContext, link), "Out of memory");
    }
    return bytes;
}

static void lk_engine_shared_retain(void *opaque, void *bytes)
{
    lk_shared_retain(bytes);
}

static void lk_engine_shared_release(void *opaque, void *bytes)
{
    lk_shared_release(bytes);
}

JSRuntime *lk_runtime_create(void *bun_vm)
{
    if (lk_thread_runtime)
        abort();
    LkRuntime *runtime = calloc(1, sizeof(*runtime));
    if (!runtime)
        abort();
    runtime->rt = JS_NewRuntime();
    if (!runtime->rt)
        abort();
    runtime->bun_vm = bun_vm;
    init_list_head(&runtime->reporting);
    JS_SetRuntimeOpaque(runtime->rt, runtime);
    JS_SetSharedArrayBufferFunctions(runtime->rt, &(JSSharedArrayBufferFunctions){
        .sab_alloc = lk_engine_shared_alloc,
        .sab_free = lk_engine_shared_release,
        .sab_dup = lk_engine_shared_retain,
        .sab_opaque = runtime->rt,
    });
    lk_thread_runtime = runtime;
    lk_register_internal_class(runtime, &runtime->host_function_class, &(JSClassDef){
        .class_name = "Function",
        .finalizer = lk_host_function_finalizer,
        .gc_mark = lk_host_function_mark,
        .call = lk_host_function_call,
    });
    lk_register_internal_class(runtime, &runtime->realm_class, &(JSClassDef){
        .class_name = "Realm",
        .finalizer = lk_realm_finalizer,
        .gc_mark = lk_realm_mark,
    });
    return runtime->rt;
}

static void lk_drop_job(JSRuntime *rt, JSJobEntry *job)
{
    JSContext *ctx = job->ctx;
    list_del(&job->link);
    js_free_job(rt, job);
    JS_FreeContext(ctx);
}

/// Drops the jobs of one realm, or of all of them without `ctx`.
static void lk_drop_jobs_of(JSRuntime *rt, const JSContext *ctx)
{
    struct list_head dropped, *el, *next;
    init_list_head(&dropped);
    list_for_each_safe(el, next, &rt->job_list) {
        if (ctx && list_entry(el, JSJobEntry, link)->ctx != ctx)
            continue;
        list_del(el);
        list_add_tail(el, &dropped);
    }
    while (!list_empty(&dropped))
        lk_drop_job(rt, list_entry(dropped.next, JSJobEntry, link));
}

static void lk_drop_jobs(JSRuntime *rt)
{
    while (!list_empty(&rt->job_list))
        lk_drop_jobs_of(rt, NULL);
}

static void lk_drop_engine_roots(JSRuntime *rt)
{
    JSValue exception = rt->current_exception;
    rt->current_exception = JS_UNINITIALIZED;
    JS_FreeValueRT(rt, exception);
    JS_FreeValueRT(rt, rt->exception_async_context);
    rt->exception_async_context = JS_UNDEFINED;
    JS_SetAsyncContext(rt, JS_UNDEFINED);
    lk_drop_jobs(rt);
}

int64_t lk_runtime_destroy(JSRuntime *rt)
{
    LkRuntime *runtime = lk_runtime_of(rt);
    rt->in_free = true;
    runtime->depth = 0;
    lk_pool_drain(runtime, 0);
    size_t mark = lk_scope_open(runtime);
    lk_states_release(rt, runtime->states);
    lk_drop_engine_roots(rt);
    lk_scope_close(runtime, mark);
    bool finalized;
    do {
        mark = lk_scope_open(runtime);
        JS_RunGC(rt);
        finalized = runtime->dead != NULL;
        lk_scope_close(runtime, mark);
    } while (finalized);
    lk_states_destroy(rt, runtime->states);
    int64_t left = 0;
    struct list_head *el;
    list_for_each(el, &rt->gc_obj_list)
        left++;
    if (!left)
        JS_FreeRuntime(rt);
    while (runtime->classes) {
        LkClass *next = runtime->classes->next;
        free(runtime->classes);
        runtime->classes = next;
    }
    free(runtime->pool);
    free(runtime);
    lk_thread_runtime = NULL;
    return left;
}

/// Stands for the parser in a program that was cut without it: `eval`, `new Function` and a module of text end here.
static JSValue lk_parser_missing(JSContext *ctx, JSValueConst this_value, const char *input, size_t length, const char *filename, int line, int flags, int scope)
{
    return JS_ThrowTypeError(ctx, "the JavaScript parser was left out of this executable");
}

/// Gives the engine its parser. A program that was cut without it has nothing in the place of this function
/// (`src/lokma/cut/conditions.txt`).
__attribute__((noinline)) static void lk_parser_use(JSContext *ctx)
{
    ctx->eval_internal = __JS_EvalInternal;
}

/// Whether this program was cut without the parser. Such a program runs its entry point itself, without the text of `bun:main`.
bool Lokma__runsWithoutParser(JSContext *ctx)
{
    return ctx->eval_internal == lk_parser_missing;
}

JSContext *lk_context_create(JSRuntime *rt, void *bun_vm)
{
    JSContext *ctx = JS_NewContext(rt);
    if (!ctx)
        return NULL;
    ctx->eval_internal = lk_parser_missing;
    lk_parser_use(ctx);
    LkContext *context = calloc(1, sizeof(*context));
    if (!context)
        abort();
    context->ctx = ctx;
    context->runtime = lk_runtime_of(rt);
    context->bun_vm = bun_vm;
    JSValue realm = JS_NewObjectProtoClass(ctx, JS_NULL, context->runtime->realm_class);
    if (JS_IsException(realm))
        abort();
    JS_SetOpaque(realm, context);
    JS_SetClassProto(ctx, context->runtime->realm_class, realm);
    JS_SetContextOpaque(ctx, context);
    return ctx;
}

/// The engine notes per context whether `Array.prototype` and `Object.prototype` have no indexed properties, and only in
/// the context that adds one. With shared prototypes neither context can rely on that from here on.
static JSContext *lk_context_copy(JSContext *host, JSValueConst scope)
{
    JSRuntime *rt = host->rt;
    JSContext *ctx = js_mallocz_rt(rt, sizeof(*ctx));
    if (!ctx)
        return NULL;
    ctx->class_proto = js_malloc_rt(rt, sizeof(ctx->class_proto[0]) * rt->class_count);
    if (!ctx->class_proto) {
        js_free_rt(rt, ctx);
        return NULL;
    }
    JS_REF_COUNT(ctx) = 1;
    add_gc_object(rt, &ctx->header, JS_GC_OBJ_TYPE_JS_CONTEXT);
    ctx->rt = rt;
    list_add_tail(&ctx->link, &rt->context_list);
    init_list_head(&ctx->loaded_modules);
    init_list_head(&ctx->held_jobs);
    ctx->legacy_input = JS_UNDEFINED;
    ctx->legacy_bytecode = JS_UNDEFINED;
    ctx->legacy_assigned_input = JS_UNDEFINED;
    for (int i = 0; i < rt->class_count; i++)
        ctx->class_proto[i] = js_dup(host->class_proto[i]);
    for (int i = 0; i < JS_NATIVE_ERROR_COUNT; i++)
        ctx->native_error_proto[i] = js_dup(host->native_error_proto[i]);
    ctx->std_array_prototype = host->std_array_prototype;
    ctx->std_array_iterator = host->std_array_iterator;
    ctx->array_shape = host->array_shape ? js_dup_shape(host->array_shape) : NULL;
    ctx->arguments_shape = host->arguments_shape ? js_dup_shape(host->arguments_shape) : NULL;
    ctx->mapped_arguments_shape = host->mapped_arguments_shape ? js_dup_shape(host->mapped_arguments_shape) : NULL;
    ctx->regexp_shape = host->regexp_shape ? js_dup_shape(host->regexp_shape) : NULL;
    ctx->regexp_result_shape = host->regexp_result_shape ? js_dup_shape(host->regexp_result_shape) : NULL;
    ctx->object_shape = host->object_shape ? js_dup_shape(host->object_shape) : NULL;
    ctx->function_shape = host->function_shape ? js_dup_shape(host->function_shape) : NULL;
    ctx->function_proto = js_dup(host->function_proto);
    ctx->function_ctor = js_dup(host->function_ctor);
    ctx->array_ctor = js_dup(host->array_ctor);
    ctx->regexp_ctor = js_dup(host->regexp_ctor);
    ctx->promise_ctor = js_dup(host->promise_ctor);
    ctx->error_ctor = js_dup(host->error_ctor);
    ctx->error_back_trace = js_dup(host->error_back_trace);
    ctx->error_prepare_stack = js_dup(host->error_prepare_stack);
    ctx->error_stack_trace_limit = js_dup(host->error_stack_trace_limit);
    ctx->iterator_ctor = js_dup(host->iterator_ctor);
    ctx->iterator_ctor_getset = js_dup(host->iterator_ctor_getset);
    ctx->async_iterator_proto = js_dup(host->async_iterator_proto);
    ctx->array_proto_values = js_dup(host->array_proto_values);
    ctx->array_iterator_next = js_dup(host->array_iterator_next);
    ctx->throw_type_error = js_dup(host->throw_type_error);
    ctx->eval_obj = js_dup(host->eval_obj);
    ctx->global_obj = js_dup(host->global_obj);
    ctx->global_var_obj = js_dup(JS_IsUndefined(scope) ? host->global_var_obj : scope);
    ctx->monotonic_origin = host->monotonic_origin;
    ctx->random_state = host->random_state;
    ctx->interrupt_counter = host->interrupt_counter;
    ctx->compile_regexp = host->compile_regexp;
    ctx->eval_internal = host->eval_internal;
    return ctx;
}

JSContext *lk_context_share(JSContext *host, JSValueConst scope)
{
    host = lk_context_host(host);
    LkContext *shared = lk_context(host);
    JSContext *ctx = lk_context_copy(host, scope);
    if (!ctx)
        return NULL;
    LkContext *context = calloc(1, sizeof(*context));
    if (!context)
        abort();
    context->ctx = ctx;
    context->runtime = shared->runtime;
    context->bun_vm = shared->bun_vm;
    JSValue realm = JS_NewObjectProtoClass(ctx, JS_NULL, context->runtime->realm_class);
    if (JS_IsException(realm)) {
        free(context);
        JS_FreeContext(ctx);
        return NULL;
    }
    context->host = shared;
    context->host_ctx = JS_DupContext(host);
    JS_SetOpaque(realm, context);
    JS_SetClassProto(ctx, context->runtime->realm_class, realm);
    JS_SetContextOpaque(ctx, context);
    return ctx;
}

void lk_context_release(JSContext *ctx)
{
    JS_FreeContext(ctx);
}

void lk_context_retire(JSContext *ctx)
{
    lk_context(ctx)->is_retired = true;
    lk_runtime(ctx)->has_retired_realm = true;
}

void lk_context_destroy(JSContext *ctx)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    JS_FreeContext(ctx);
    lk_scope_close(runtime, mark);
}

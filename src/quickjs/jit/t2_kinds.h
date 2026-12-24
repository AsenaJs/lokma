/// What `OP_inlined` can be. All layers of the second listing (t2_inline.h) share this one operation, because no other number is left for them.
///
///     byte 0    OP_inlined
///     byte 1    the kind, a line of this table
///     byte 2    how far a kind that can jump jumps, counted from here, in four bytes. The number of a captured variable for those that read one
///     byte 6    the number of a part, in two bytes
///
/// `depth` is how deep the stack is behind the operation. It can use `level`, how deep it was, and `part`. A kind that jumps leaves the stack as it was
/// where it jumps to. Whoever measures the stack, looks for jumps or runs a listing asks here and knows no kind by itself. Kinds 0 to 31 are calls.
#ifndef T2_KINDS_H
#define T2_KINDS_H

/// is_code: goes on if the function on the stack has the code of `part`, and otherwise jumps to where the call stands unchanged.
/// enter: arguments that are missing and the variables of the function come onto the stack.
/// leave: the value on top takes the place of all that the part has on the stack.
/// captured, captured_check: the value of a variable that the function of the part has captured. It is read through the function, which lies on the
///     stack as long as the part runs, so nobody has to know in between whose captured variables count. The second one asks whether it has a value yet.
/// is_constructor: is_code for `new`. The function lies there twice, the upper one is `new.target`: it has to be the same one, and a constructor.
/// born: the new object takes the place of the lower one of the two. From here on the part runs like that of a method.
/// home_object: the object that the function of the part was defined on, or `undefined`. The initializer of a class's fields asks for it.
#define T2_KINDS(K) \
    K(0, is_code, level, true) \
    K(1, enter, part->stack_at, false) \
    K(2, leave, part->result_at + 1, false) \
    K(3, captured, level + 1, false) \
    K(4, captured_check, level + 1, false) \
    K(5, home_object, level + 1, false) \
    K(6, is_constructor, level, true) \
    K(7, born, level, false)

#define T2K_NUMBER(number, name, depth, jumps) T2K_##name = number,
enum { T2_KINDS(T2K_NUMBER) T2K_COUNT };
#undef T2K_NUMBER

/// `kind` is the second byte of an operation.
static const JSPart *t2k_part(const JSFunctionBytecode *listing, const uint8_t *kind) { return &listing->parts->list[get_u16(kind + 5)]; }

static bool t2k_jumps(const uint8_t *kind)
{
    static const bool jumps[] = {
#define T2K_JUMPS(number, name, depth, does_jump) [number] = does_jump,
        T2_KINDS(T2K_JUMPS)
#undef T2K_JUMPS
    };
    assert(*kind < countof(jumps));
    return jumps[*kind];
}

static int t2k_depth(const JSFunctionBytecode *listing, const uint8_t *kind, int level)
{
    const JSPart *part = t2k_part(listing, kind);
    switch (*kind) {
#define T2K_DEPTH(number, name, depth, jumps) case number: return depth;
        T2_KINDS(T2K_DEPTH)
#undef T2K_DEPTH
    default: abort();
    }
}

/// What the interpreter does for a kind. `stack` is the start of the stack, `sp` its end. False after an exception.
typedef bool T2KindRuns(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps);

static bool t2k_is_code(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    JSValueConst function = stack[part->function_at];
    *jumps = T2_TAG(function) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(function)->class_id != JS_CLASS_BYTECODE_FUNCTION
        || JS_VALUE_GET_OBJ(function)->u.func.function_bytecode != part->code;
    return true;
}

static bool t2k_enter(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    while (*sp < stack + part->stack_at)
        *(*sp)++ = JS_UNDEFINED;
    return true;
}

static bool t2k_leave(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    JSValue result = *--*sp;
    while (*sp > stack + part->result_at)
        JS_FreeValue(ctx, *--*sp);
    *(*sp)++ = result;
    return true;
}

static bool t2k_captured(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    *(*sp)++ = js_dup(*JS_VALUE_GET_OBJ(stack[part->function_at])->u.func.var_refs[get_u32(kind + 1)]->pvalue);
    return true;
}

static bool t2k_captured_check(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    const uint32_t index = get_u32(kind + 1);
    JSVarRef *var_ref = JS_VALUE_GET_OBJ(stack[part->function_at])->u.func.var_refs[index];
    JSValue v = *var_ref->pvalue;
    v = JS_IsUninitialized(v) ? js_read_uninitialized(ctx, var_ref, part->code->closure_var[index].var_name) : js_dup(v);
    if (JS_IsException(v))
        return false;
    *(*sp)++ = v;
    return true;
}

static bool t2k_home_object(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    JSObject *home = JS_VALUE_GET_OBJ(stack[part->function_at])->u.func.home_object;
    *(*sp)++ = home ? js_dup(JS_MKPTR(JS_TAG_OBJECT, home)) : JS_UNDEFINED;
    return true;
}

static bool t2k_is_constructor(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    JSValueConst function = stack[part->function_at], under = stack[part->result_at];
    t2k_is_code(ctx, stack, sp, part, kind, jumps);
    *jumps = *jumps || T2_TAG(under) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(under) != JS_VALUE_GET_OBJ(function) || !JS_VALUE_GET_OBJ(function)->is_constructor;
    return true;
}

/// `function` is a constructor and lies in the place under it as well, where the new object goes.
static bool t2_bear(JSContext *ctx, JSValue *function)
{
    JSValue object = js_create_from_ctor(ctx, *function, JS_CLASS_OBJECT), under = function[-1];
    if (unlikely(JS_IsException(object)))
        return false;
    function[-1] = object;
    JS_FreeValue(ctx, under);
    return true;
}

static bool t2k_born(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    return t2_bear(ctx, &stack[part->function_at]);
}

static no_inline bool t2_run_kind(JSContext *ctx, JSStackFrame *sf, JSValue **sp, const uint8_t *kind, bool *jumps)
{
    static T2KindRuns *const runs[] = {
#define T2K_RUNS(number, name, depth, does_jump) [number] = t2k_##name,
        T2_KINDS(T2K_RUNS)
#undef T2K_RUNS
    };
    const JSFunctionBytecode *listing = js_code_of(sf);
    assert(*kind < countof(runs));
    return runs[*kind](ctx, sf->var_buf + listing->var_count, sp, t2k_part(listing, kind), kind, jumps);
}

#endif

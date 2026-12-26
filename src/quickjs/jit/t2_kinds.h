/// What `OP_inlined` can be. All layers of the second listing (t2_inline.h) share this one operation, because no other number is left for them.
///
///     byte 0    OP_inlined
///     byte 1    the kind, a line of this table
///     byte 2    how far a kind that can jump jumps, counted from here, in four bytes
///     byte 6    the number of a part, in two bytes
///
/// `depth` is how deep the stack is behind the operation. It can use `level`, how deep it was, and `part`. A kind that jumps leaves the stack as it was
/// where it jumps to. Whoever measures the stack, looks for jumps or runs a listing asks here and knows no kind by itself. Kinds 0 to 31 are calls.
#ifndef T2_KINDS_H
#define T2_KINDS_H

/// is_code: goes on if the function on the stack has the code of `part`, and otherwise jumps to where the call stands unchanged.
/// enter: arguments that are missing and the variables of the function come onto the stack.
/// leave: the value on top takes the place of all that the part has on the stack.
#define T2_KINDS(K) \
    K(0, is_code, level, true) \
    K(1, enter, part->stack_at, false) \
    K(2, leave, part->result_at + 1, false)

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
typedef bool T2KindRuns(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, bool *jumps);

static bool t2k_is_code(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, bool *jumps)
{
    JSValueConst function = stack[part->function_at];
    *jumps = T2_TAG(function) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(function)->class_id != JS_CLASS_BYTECODE_FUNCTION
        || JS_VALUE_GET_OBJ(function)->u.func.function_bytecode != part->code;
    return true;
}

static bool t2k_enter(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, bool *jumps)
{
    while (*sp < stack + part->stack_at)
        *(*sp)++ = JS_UNDEFINED;
    return true;
}

static bool t2k_leave(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, bool *jumps)
{
    JSValue result = *--*sp;
    while (*sp > stack + part->result_at)
        JS_FreeValue(ctx, *--*sp);
    *(*sp)++ = result;
    return true;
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
    return runs[*kind](ctx, sf->var_buf + listing->var_count, sp, t2k_part(listing, kind), jumps);
}

#endif

/// The operations of t2.h, written once. With T2_STENCILS each operand is an unknown address that is filled in when the
/// machine code is put together, without it an operand is read from the code.

#undef S
#undef SA
#undef SB
#undef SD
#undef A
#undef B
#undef D
#undef X
#undef IC
#undef VALUE
#undef PTR
#undef NO_IP
#undef NEXT
#undef JUMP
#undef T2_CONTINUE
#undef CALL_HELPER
#undef FAR
#undef OWNED_A
#undef OWNED_B
#undef REF
#undef REF_OF
#undef T2_OP

#define S(offset) (*(JSValue *)((char *)fp + (intptr_t)(offset)))

#ifdef T2_STENCILS
#define SA (*(JSValue *)((char *)fp + (uintptr_t)T2_HOLE_A))
#define SB (*(JSValue *)((char *)fp + (uintptr_t)T2_HOLE_B))
#define SD (*(JSValue *)((char *)fp + (uintptr_t)T2_HOLE_D))
#define A ((int32_t)(uint32_t)(uintptr_t)T2_HOLE_A)
#define B ((int32_t)(uint32_t)(uintptr_t)T2_HOLE_B)
#define D ((int32_t)(uint32_t)(uintptr_t)T2_HOLE_D)
#define X ((uint32_t)(uintptr_t)T2_HOLE_X)
#define IC ((T2IC *)T2_HOLE_P)
#define VALUE ((JSValue *)T2_HOLE_P)
#define PTR (*(void *const *)T2_HOLE_P)
/// Machine code has no list of operations to point into. Whatever is in the register stays there.
#define NO_IP ({ const uint64_t *none_; __asm__("" : "=r"(none_)); none_; })
#define NEXT __attribute__((musttail)) return T2_HOLE_NEXT(NO_IP, fp, ctx, sf)
#define JUMP __attribute__((musttail)) return T2_HOLE_JUMP(NO_IP, fp, ctx, sf)
#define T2_CONTINUE(to) __attribute__((musttail)) return ((T2Op)(uintptr_t)(to))(NO_IP, fp, ctx, sf)
#define CALL_HELPER T2_HOLE_CALL(ctx, sf, &SA, PTR)
/// A function of the runtime as the stencils see it: nothing is known about it but its arguments.
#define FAR(name) T2_FAR_##name
/// T2_STENCILS is one of four numbers: which of the two operands are taken over.
#define OWNED_A (T2_STENCILS & 1)
#define OWNED_B (T2_STENCILS & 2)
#define T2_NAMED_FORM(form, name) t2_form##form##_##name
#define T2_FORM(form, name) T2_NAMED_FORM(form, name)
#define T2_OP(name) __attribute__((used)) T2_CC JSValue T2_FORM(T2_STENCILS, name)(T2_PARAMS)
/// Reads a captured variable's place. `B` counts in bytes.
#define REF (*(JSVarRef *const *)((const char *)sf->closure_refs + (uintptr_t)T2_HOLE_B))
#define REF_OF (*(JSVarRef *const *)((const char *)JS_VALUE_GET_OBJ(SA)->u.func.var_refs + (uintptr_t)T2_HOLE_B))
#else
#define A (((const int32_t *)ip)[2])
#define B (((const int32_t *)ip)[3])
#define D (((const int32_t *)ip)[4])
#define X (((const uint32_t *)ip)[5])
#define PTR ((void *)(uintptr_t)ip[3])
#define IC ((T2IC *)PTR)
#define VALUE ((JSValue *)PTR)
#define SA S(A)
#define SB S(B)
#define SD S(D)
#define OWNED_A (X & T2_X_OWNS_A)
#define OWNED_B (X & T2_X_OWNS_B)
#define REF (*(JSVarRef *const *)((const char *)sf->closure_refs + B))
#define REF_OF (*(JSVarRef *const *)((const char *)JS_VALUE_GET_OBJ(SA)->u.func.var_refs + B))
#define NEXT __attribute__((musttail)) return ((T2Op)(uintptr_t)ip[T2_WORDS])(ip + T2_WORDS, fp, ctx, sf)
#define JUMP do { ip = (const uint64_t *)((const char *)ip + D); __attribute__((musttail)) return ((T2Op)(uintptr_t)ip[0])(ip, fp, ctx, sf); } while (0)
#define T2_CONTINUE(to) __attribute__((musttail)) return ((T2Op)(uintptr_t)(to)[0])((to), fp, ctx, sf)
#define CALL_HELPER t2_helpers[B](ctx, sf, &SA, PTR)
#define FAR(name) name
#define T2_OP(name) static T2_CC JSValue t2_op_##name(T2_PARAMS)
#endif

#define THROW return FAR(t2_throw)(sf, fp, X)
#define IS_REF(v) ((unsigned)T2_TAG(v) >= (unsigned)JS_TAG_FIRST)
#define FREE(v) do { JSValue freed_ = (v); if (IS_REF(freed_) && JS_REF_COUNT_DEC(JS_VALUE_GET_PTR(freed_)) <= 0) FAR(t2_free)(ctx, freed_); } while (0)

T2_OP(dup) { SD = js_dup(SA); NEXT; }
T2_OP(move) { SD = SA; NEXT; }
/// The first operation of a function, until it is judged. `PTR` is the number of runs that are left.
T2_OP(count) { uint32_t *left = PTR; if (unlikely(--*left == 0)) FAR(t2_judge)(sf); NEXT; }
/// Which kinds of value came by here, a bit for each tag. The second compiler reads it (jit2/).
T2_OP(note) { uint32_t *seen = (uint32_t *)VALUE; *seen |= 1u << (T2_TAG(SA) & 31); NEXT; }
/// Which function is called here.
T2_OP(note_call) {
    T2Met *met = (T2Met *)VALUE;
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(SA);
        if (likely((p->class_id == JS_CLASS_BYTECODE_FUNCTION ? (void *)p->u.func.function_bytecode : (void *)p) == met->what)) { met->times++; NEXT; }
        FAR(t2_note_other)(met, p);
    }
    NEXT;
}
T2_OP(int) { SD = JS_MKVAL(JS_TAG_INT, A); NEXT; }
T2_OP(imm) { SD = JS_MKVAL(B, A); NEXT; }
/// The constants that a program writes most, known to the compiler: two instructions in place of six.
T2_OP(undefined) { SD = JS_UNDEFINED; NEXT; }
T2_OP(null) { SD = JS_NULL; NEXT; }
T2_OP(no) { SD = JS_FALSE; NEXT; }
T2_OP(yes) { SD = JS_TRUE; NEXT; }
T2_OP(constant) { SD = js_dup(*VALUE); NEXT; }
T2_OP(string) { JS_REF_COUNT_INC(PTR); SD = JS_MKPTR(JS_TAG_STRING, PTR); NEXT; }
T2_OP(free) { FREE(SA); NEXT; }
T2_OP(put) { JSValue old = SD; SD = SA; FREE(old); NEXT; }
T2_OP(put_dup) { JSValue old = SD; SD = js_dup(SA); FREE(old); NEXT; }
T2_OP(put_imm) { JSValue old = SD; SD = JS_MKVAL(B, A); FREE(old); NEXT; }
T2_OP(check) { if (unlikely(T2_TAG(SA) == JS_TAG_UNINITIALIZED)) { FAR(t2_throw_uninitialized)(ctx, sf, B, false, PTR); THROW; } NEXT; }
T2_OP(ref) { SD = js_dup(*REF->pvalue); NEXT; }
/// The value of a captured variable without a count of its own, for an operation that only looks at it and comes before anything that could
/// change the variable. A variable that may be unborn is never lent: reading it can run a script (js_read_uninitialized).
T2_OP(ref_lend) { SD = *REF->pvalue; NEXT; }
T2_OP(ref_check) {
    JSValue v = *REF->pvalue;
    if (unlikely(T2_TAG(v) == JS_TAG_UNINITIALIZED)) { if (unlikely(FAR(t2_read_uninitialized)(ctx, sf, B, &SD, PTR))) THROW; NEXT; }
    SD = js_dup(v);
    NEXT;
}
/// The same three for a function that stands in place of its call: the captured variables are those of the function `SA`.
T2_OP(ref_of) { SD = js_dup(*REF_OF->pvalue); NEXT; }
T2_OP(ref_of_lend) { SD = *REF_OF->pvalue; NEXT; }
T2_OP(ref_of_check) {
    JSValue v = *REF_OF->pvalue;
    if (unlikely(T2_TAG(v) == JS_TAG_UNINITIALIZED)) { if (unlikely(FAR(t2_read_uninitialized_of)(ctx, sf, &SA, B, &SD, PTR))) THROW; NEXT; }
    SD = js_dup(v);
    NEXT;
}
/// The object that the function `SA` was defined on.
T2_OP(home_of) {
    JSObject *home = JS_VALUE_GET_OBJ(SA)->u.func.home_object;
    if (home) { JS_REF_COUNT_INC(home); SD = JS_MKPTR(JS_TAG_OBJECT, home); } else { SD = JS_UNDEFINED; }
    NEXT;
}
/// A step of a loop of the engine, done as the interpreter does it. `SA` lies behind the last value on the stack.
T2_OP(loop_step) { if (unlikely(FAR(t2_loop_step)(ctx, sf, &SA, PTR) < 0)) THROW; NEXT; }
T2_OP(jloop_step) {
    int way = FAR(t2_loop_step)(ctx, sf, &SA, PTR);
    if (unlikely(way < 0)) THROW;
    if (way) JUMP;
    NEXT;
}
#define LOOP_STEP do { int way_ = FAR(t2_loop_step)(ctx, sf, &SA, PTR); if (unlikely(way_ < 0)) THROW; if (way_) JUMP; NEXT; } while (0)
/// The next turn of `map`, whose callback names one argument or two. An element that does not lie in the list goes the way of `jloop_step`.
T2_OP(jnext_map) {
    JSValue *at = &SA;
    const int32_t k = T2_INT(at[-2]);
    if (unlikely(k >= T2_INT(at[-1]))) JUMP;
    const JSObject *p = JS_VALUE_GET_OBJ(at[-5]);
    if (likely((uint32_t)k < p->u.array.count)) {
        at[1] = js_dup(p->u.array.u.values[k]);
        at[0] = JS_UNDEFINED;
        at[-2] = JS_MKVAL(JS_TAG_INT, k + 1);
        NEXT;
    }
    LOOP_STEP;
}
/// The same of `reduce`, two arguments or three. What it has so far goes over to the callback.
T2_OP(jnext_reduce) {
    JSValue *at = &SA;
    const int32_t k = T2_INT(at[-2]);
    if (unlikely(k >= T2_INT(at[-1]))) JUMP;
    const JSObject *p = JS_VALUE_GET_OBJ(at[-5]);
    if (likely((uint32_t)k < p->u.array.count)) {
        at[2] = js_dup(p->u.array.u.values[k]);
        at[1] = at[-3];
        at[0] = JS_UNDEFINED;
        at[-3] = JS_UNDEFINED;
        at[-2] = JS_MKVAL(JS_TAG_INT, k + 1);
        NEXT;
    }
    LOOP_STEP;
}
/// Whether a loop begins here. Most of what is no loop is no list, or one with holes, and that is seen without a call.
T2_OP(jno_loop) {
    JSValue *at = &SA;
    if (T2_TAG(at[-2]) != JS_TAG_OBJECT) JUMP;
    const JSObject *p = JS_VALUE_GET_OBJ(at[-2]);
    if (p->class_id != JS_CLASS_ARRAY || !(T2_FLAGS_OF(p) & T2_IS_FAST)) JUMP;
    LOOP_STEP;
}
#undef LOOP_STEP
/// The position of the turn that runs. `SB` is that of the next one.
T2_OP(turn) { SD = JS_MKVAL(JS_TAG_INT, T2_INT(SB) - 1); NEXT; }
/// Puts what the callback of `map` gave behind the other answers.
T2_OP(append_turn) {
    JSValue *at = &SA;
    JSObject *r = JS_VALUE_GET_OBJ(at[-4]);
    const uint32_t k = (uint32_t)T2_INT(at[-3]) - 1;
    if (likely(r->class_id == JS_CLASS_ARRAY && (T2_FLAGS_OF(r) & (T2_IS_EXTENSIBLE | T2_IS_FAST)) == (T2_IS_EXTENSIBLE | T2_IS_FAST) && r->u.array.count == k && k < r->u.array.u1.size)
        && likely(T2_TAG(r->prop[0].u.value) == JS_TAG_INT && (uint32_t)T2_INT(r->prop[0].u.value) > k)) {
        r->u.array.u.values[k] = at[-1];
        r->u.array.count = k + 1;
        NEXT;
    }
    if (unlikely(FAR(t2_loop_step)(ctx, sf, at, PTR) < 0)) THROW;
    NEXT;
}
T2_OP(ref_put) { JSValue *at = REF->pvalue, old = *at; *at = SA; FREE(old); NEXT; }
T2_OP(ref_put_check) {
    JSValue *at = REF->pvalue, old = *at;
    if (unlikely(T2_TAG(old) == JS_TAG_UNINITIALIZED)) { FAR(t2_throw_uninitialized)(ctx, sf, B, true, PTR); THROW; }
    *at = SA;
    FREE(old);
    NEXT;
}

#define T2_NUMBER(v, to) (T2_TAG(v) == JS_TAG_FLOAT64 ? ((to) = JS_VALUE_GET_FLOAT64(v), true) : T2_TAG(v) == JS_TAG_INT ? ((to) = T2_INT(v), true) : false)
#define BINARY_SLOW(opcode) do { if (unlikely(FAR(t2_binary_slow)(ctx, sf, fp, A, B, D, X, PTR, opcode))) THROW; NEXT; } while (0)

/// In small code numbers with a fraction take the long way.
#undef IF_FLOATS
#if defined(T2_STENCILS) && defined(T2_SMALL)
#define IF_FLOATS(...)
#else
#define IF_FLOATS(...) __VA_ARGS__
#endif

#define T2_ARITHMETIC(name, opcode, INTS, FLOATS) \
    T2_OP(name##_ss) { \
        if (likely((T2_TAG(SA) | T2_TAG(SB)) == 0)) { int32_t x = T2_INT(SA), y = T2_INT(SB); INTS } \
        IF_FLOATS({ double x, y; if (T2_NUMBER(SA, x) && T2_NUMBER(SB, y)) { SD = FLOATS; NEXT; } }) \
        BINARY_SLOW(opcode); \
    } \
    T2_OP(name##_si) { \
        if (likely(T2_TAG(SA) == 0)) { int32_t x = T2_INT(SA), y = B; INTS } \
        IF_FLOATS(if (T2_TAG(SA) == JS_TAG_FLOAT64) { double x = JS_VALUE_GET_FLOAT64(SA), y = B; SD = FLOATS; NEXT; }) \
        BINARY_SLOW(opcode); \
    }

T2_ARITHMETIC(add, OP_add, { int32_t r; if (likely(!__builtin_add_overflow(x, y, &r))) { SD = js_int32(r); NEXT; } SD = js_float64((double)x + y); NEXT; }, js_float64(x + y))
T2_ARITHMETIC(sub, OP_sub, { int32_t r; if (likely(!__builtin_sub_overflow(x, y, &r))) { SD = js_int32(r); NEXT; } SD = js_float64((double)x - y); NEXT; }, js_float64(x - y))
T2_ARITHMETIC(mul, OP_mul, { int64_t r = (int64_t)x * y; if (likely((int32_t)r == r && (r != 0 || (x | y) >= 0))) { SD = js_int32(r); NEXT; } SD = js_float64(r == 0 ? -0.0 : (double)r); NEXT; }, js_float64(x * y))
T2_ARITHMETIC(div, OP_div, { SD = js_number((double)x / (double)y); NEXT; }, js_number(x / y))

#define T2_INTEGERS(name, opcode, CONDITION, RESULT) \
    T2_OP(name##_ss) { \
        if (likely((T2_TAG(SA) | T2_TAG(SB)) == 0)) { int32_t x = T2_INT(SA), y = T2_INT(SB); if (likely(CONDITION)) { SD = RESULT; NEXT; } } \
        BINARY_SLOW(opcode); \
    } \
    T2_OP(name##_si) { \
        if (likely(T2_TAG(SA) == 0)) { int32_t x = T2_INT(SA), y = B; if (likely(CONDITION)) { SD = RESULT; NEXT; } } \
        BINARY_SLOW(opcode); \
    }

T2_INTEGERS(mod, OP_mod, x >= 0 && y > 0, js_int32(x % y))
T2_INTEGERS(and, OP_and, true, js_int32(x & y))
T2_INTEGERS(or, OP_or, true, js_int32(x | y))
T2_INTEGERS(xor, OP_xor, true, js_int32(x ^ y))
T2_INTEGERS(shl, OP_shl, true, js_int32((uint32_t)x << (y & 31)))
T2_INTEGERS(sar, OP_sar, true, js_int32(x >> (y & 31)))
T2_INTEGERS(shr, OP_shr, true, js_uint32((uint32_t)x >> (y & 31)))
T2_OP(pow) { BINARY_SLOW(OP_pow); }

/// `===` without C: values of the same kind that have an address, and `undefined` or `null` beside another kind. Two texts with different
/// addresses are only known to be different if both are names, because a name is there once. If one of the values would die, C does it all.
#undef T2_NOT_DECIDED
#undef T2_DECIDED
#undef T2_LIVES
#undef T2_LET_GO
#undef T2_COUNT
#define T2_COUNT(v) JS_REF_COUNT(JS_VALUE_GET_PTR(v))
/// Whether somebody else holds the value too, so that letting go of it frees nothing.
#define T2_LIVES(v) (!IS_REF(v) || JS_REF_COUNT(JS_VALUE_GET_PTR(v)) > 1)
#define T2_LET_GO(v) do { if (IS_REF(v)) JS_REF_COUNT_DEC(JS_VALUE_GET_PTR(v)); } while (0)
#define T2_NOT_DECIDED(WAY)
#define T2_DECIDED(WAY) \
    if (likely(T2_TAG(SA) == T2_TAG(SB))) { \
        bool same = JS_VALUE_GET_PTR(SA) == JS_VALUE_GET_PTR(SB); \
        if ((T2_TAG(SA) == JS_TAG_OBJECT || T2_TAG(SA) == JS_TAG_SYMBOL \
                || (T2_TAG(SA) == JS_TAG_STRING && (same || (T2_IS_NAME(JS_VALUE_GET_PTR(SA)) && T2_IS_NAME(JS_VALUE_GET_PTR(SB)))))) \
            && likely((!OWNED_A || JS_REF_COUNT(JS_VALUE_GET_PTR(SA)) > 1 + same) && (!OWNED_B || JS_REF_COUNT(JS_VALUE_GET_PTR(SB)) > 1 + same))) { \
            if (OWNED_A) JS_REF_COUNT_DEC(JS_VALUE_GET_PTR(SA)); \
            if (OWNED_B) JS_REF_COUNT_DEC(JS_VALUE_GET_PTR(SB)); \
            WAY; \
        } \
    } else if ((T2_TAG(SA) == JS_TAG_UNDEFINED || T2_TAG(SA) == JS_TAG_NULL) && likely(!OWNED_B || T2_LIVES(SB))) { \
        bool same = false; \
        if (OWNED_B) T2_LET_GO(SB); \
        WAY; \
    }

/// `===` with a whole number, which is the same as nothing but a number. A value that has to be let go of is left to C. The empty instruction
/// keeps the compiler from holding the tag in a register, which would cost the way of two whole numbers one instruction more.
#undef T2_NO_NUMBER
#define T2_NO_NUMBER(WAY) \
    __asm__("" : : : "memory"); \
    if (OWNED_A ? (unsigned)T2_TAG(SA) <= JS_TAG_UNDEFINED : T2_TAG(SA) != JS_TAG_FLOAT64) WAY;

/// `name` jumps if the comparison holds, `n##name` if it does not hold: with NaN these are not each other's opposite.
#define T2_COMPARE(name, opcode, SIGN, DECIDED, NO_NUMBER) \
    T2_OP(j##name##_ss) { \
        if (likely((T2_TAG(SA) | T2_TAG(SB)) == 0)) { if (T2_INT(SA) SIGN T2_INT(SB)) JUMP; NEXT; } \
        DECIDED(if (same) JUMP; NEXT) \
        int r = FAR(t2_compare_slow)(ctx, sf, fp, A, B, X, PTR, opcode); \
        if (unlikely(r < 0)) THROW; if (r) JUMP; NEXT; \
    } \
    T2_OP(jn##name##_ss) { \
        if (likely((T2_TAG(SA) | T2_TAG(SB)) == 0)) { if (!(T2_INT(SA) SIGN T2_INT(SB))) JUMP; NEXT; } \
        DECIDED(if (!same) JUMP; NEXT) \
        int r = FAR(t2_compare_slow)(ctx, sf, fp, A, B, X, PTR, opcode); \
        if (unlikely(r < 0)) THROW; if (!r) JUMP; NEXT; \
    } \
    T2_OP(j##name##_si) { \
        if (likely(T2_TAG(SA) == 0)) { if (T2_INT(SA) SIGN B) JUMP; NEXT; } \
        NO_NUMBER(NEXT) \
        int r = FAR(t2_compare_slow)(ctx, sf, fp, A, B, X, PTR, opcode); \
        if (unlikely(r < 0)) THROW; if (r) JUMP; NEXT; \
    } \
    T2_OP(jn##name##_si) { \
        if (likely(T2_TAG(SA) == 0)) { if (!(T2_INT(SA) SIGN B)) JUMP; NEXT; } \
        NO_NUMBER(JUMP) \
        int r = FAR(t2_compare_slow)(ctx, sf, fp, A, B, X, PTR, opcode); \
        if (unlikely(r < 0)) THROW; if (!r) JUMP; NEXT; \
    } \
    T2_OP(name##_ss) { \
        if (likely((T2_TAG(SA) | T2_TAG(SB)) == 0)) { SD = js_bool(T2_INT(SA) SIGN T2_INT(SB)); NEXT; } \
        DECIDED(SD = js_bool(same); NEXT) \
        int r = FAR(t2_compare_slow)(ctx, sf, fp, A, B, X, PTR, opcode); \
        if (unlikely(r < 0)) THROW; SD = js_bool(r); NEXT; \
    }

/// `x & 4` in front of a jump, which only asks whether the result is 0.
T2_OP(jand_si) {
    if (likely(T2_TAG(SA) == 0)) { if (T2_INT(SA) & B) JUMP; NEXT; }
    int r = FAR(t2_and_slow)(ctx, sf, fp, A, B, X, PTR);
    if (unlikely(r < 0)) THROW; if (r) JUMP; NEXT;
}
T2_OP(jnand_si) {
    if (likely(T2_TAG(SA) == 0)) { if (!(T2_INT(SA) & B)) JUMP; NEXT; }
    int r = FAR(t2_and_slow)(ctx, sf, fp, A, B, X, PTR);
    if (unlikely(r < 0)) THROW; if (!r) JUMP; NEXT;
}

T2_COMPARE(lt, OP_lt, <, T2_NOT_DECIDED, T2_NOT_DECIDED)
T2_COMPARE(lte, OP_lte, <=, T2_NOT_DECIDED, T2_NOT_DECIDED)
T2_COMPARE(gt, OP_gt, >, T2_NOT_DECIDED, T2_NOT_DECIDED)
T2_COMPARE(gte, OP_gte, >=, T2_NOT_DECIDED, T2_NOT_DECIDED)
T2_COMPARE(eq, OP_eq, ==, T2_NOT_DECIDED, T2_NOT_DECIDED)
T2_COMPARE(seq, OP_strict_eq, ==, T2_DECIDED, T2_NO_NUMBER)

#define T2_TEST(name, CONDITION) \
    T2_OP(j##name) { bool r = CONDITION; if (OWNED_A) FREE(SA); if (r) JUMP; NEXT; } \
    T2_OP(jn##name) { bool r = CONDITION; if (OWNED_A) FREE(SA); if (!r) JUMP; NEXT; } \
    T2_OP(is_##name) { bool r = CONDITION; if (OWNED_A) FREE(SA); SD = js_bool(r); NEXT; } \
    T2_OP(isnt_##name) { bool r = CONDITION; if (OWNED_A) FREE(SA); SD = js_bool(!r); NEXT; }

T2_TEST(true, (likely((unsigned)T2_TAG(SA) <= JS_TAG_UNDEFINED) ? T2_INT(SA) != 0 : likely(T2_TAG(SA) == JS_TAG_OBJECT) ? !(T2_FLAGS_OF(JS_VALUE_GET_OBJ(SA)) & T2_IS_HTMLDDA) : T2_TAG(SA) == JS_TAG_STRING ? T2_LENGTH_OF(JS_VALUE_GET_STRING(SA)) != 0 : FAR(t2_truth)(ctx, SA)))
T2_TEST(nullish, (T2_TAG(SA) == JS_TAG_UNDEFINED || T2_TAG(SA) == JS_TAG_NULL))
T2_TEST(tag, (T2_TAG(SA) == B))
T2_TEST(text, (T2_TAG(SA) == JS_TAG_STRING ? (JS_VALUE_GET_PTR(SA) == PTR || FAR(t2_same_text)(JS_VALUE_GET_PTR(SA), PTR)) : T2_TAG(SA) == JS_TAG_STRING_ROPE && FAR(js_strict_eq)(ctx, SA, JS_MKPTR(JS_TAG_STRING, PTR))))
T2_TEST(type, (FAR(js_operator_typeof)(ctx, SA) == B))

T2_OP(not_bool) { SD = js_bool(!T2_INT(SA)); NEXT; }
T2_OP(goto) { JUMP; }
/// Goes on if the value is a function of a script with the bytecode `PTR`, and jumps if not.
T2_OP(jncode) {
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(SA);
        if (likely(p->class_id == JS_CLASS_BYTECODE_FUNCTION) && likely(p->u.func.function_bytecode == PTR)) NEXT;
    }
    JUMP;
}
T2_OP(loop) {
    if (unlikely(--ctx->interrupt_counter <= 0) && FAR(t2_poll)(ctx, sf, PTR)) THROW;
    JUMP;
}


/// Where the value of a read lies: as the place says, or for another shape as the table says. Once in a while the way through C, although
/// the table knows it, so that the place learns the shape that it sees now. The empty instruction keeps the compiler from joining the two
/// ways, which would cost the first one two instructions.
#undef T2_READ_AT
#define T2_READ_AT(at, p) \
    const JSValue *at; \
    if (likely((p)->shape == ic->way.shape)) { \
        at = t2_found(&ic->way, p); \
    } else { \
        const T2Known *known = t2_known(ctx->rt, (p)->shape, ic->key); \
        if (unlikely(!t2_is_known(known, (p)->shape, ic->key)) || unlikely(!--ic->patience)) goto in_c; \
        at = t2_found_at(known->holder, known->offset, p); \
        __asm__("" : "+r"(at)); \
    } \
    (void)0

T2_OP(get) {
    T2IC *ic = IC;
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(SA);
        T2_READ_AT(at, p);
        SD = js_dup(*at);
        NEXT;
    } else if (T2_TAG(SA) == JS_TAG_STRING) {
        JSObject *sp = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_STRING]);
        if (likely(sp->shape == ic->way.next_shape)) { SD = js_dup(*t2_found_at(ic->way.holder, ic->way.offset, ic->way.holder)); NEXT; }
    }
in_c:
    if (unlikely(FAR(t2_far_get)(ctx, sf, &SA, &SD, ic))) THROW;
    NEXT;
}
T2_OP(get_free) {
    T2IC *ic = IC;
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(SA);
        T2_READ_AT(at, p);
        JSValue v = js_dup(*at);
        if (JS_REF_COUNT_DEC(p) <= 0) FAR(t2_free)(ctx, SA);
        SD = v;
        NEXT;
    } else if (T2_TAG(SA) == JS_TAG_STRING) {
        JSObject *sp = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_STRING]);
        if (likely(sp->shape == ic->way.next_shape)) {
            JSValue v = js_dup(*t2_found_at(ic->way.holder, ic->way.offset, ic->way.holder));
            FREE(SA);
            SD = v;
            NEXT;
        }
    }
in_c:
    if (unlikely(FAR(t2_far_get_free)(ctx, sf, &SA, &SD, ic))) THROW;
    NEXT;
}
/// A read whose name is a number, as in a pattern. Neither a place nor the table knows such names.
T2_OP(get_number) {
    if (unlikely(OWNED_A ? FAR(t2_far_get_free)(ctx, sf, &SA, &SD, IC) : FAR(t2_far_get)(ctx, sf, &SA, &SD, IC))) THROW;
    NEXT;
}
T2_OP(length) {
    JSValue object = SA;
    if (likely(T2_TAG(object) == JS_TAG_OBJECT) && likely(JS_VALUE_GET_OBJ(object)->class_id == JS_CLASS_ARRAY)) {
        JSValue v = JS_VALUE_GET_OBJ(object)->prop[0].u.value;
        if (OWNED_A) FREE(object);
        SD = v;
        NEXT;
    }
    if (unlikely(FAR(t2_far_length)(ctx, sf, &SA, &SD, IC, OWNED_A))) THROW;
    NEXT;
}
T2_OP(set) {
    T2IC *ic = IC;
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(SA);
        JSShape *old = p->shape;
        if (likely(old == ic->way.shape)) {
            JSShape *next = ic->way.next_shape;
            if (likely(!next)) {
                JSValue *at = (JSValue *)((char *)p->prop + ic->way.offset), old_v = *at;
                *at = SB;
                FREE(old_v);
                if (OWNED_A) FREE(SA);
                NEXT;
            }
            if (likely((T2_FLAGS_OF(p) & (T2_IS_EXTENSIBLE | T2_IS_PROTOTYPE)) == T2_IS_EXTENSIBLE && next->prop_size == old->prop_size)) {
                p->prop[next->prop_count - 1].u.value = SB;
                JS_REF_COUNT_INC(next);
                p->shape = next;
                JS_REF_COUNT_DEC(old);
                if (OWNED_A) FREE(SA);
                NEXT;
            }
        }
    }
    if (unlikely(FAR(t2_far_set)(ctx, sf, &SA, &SB, ic, OWNED_A))) THROW;
    NEXT;
}
T2_OP(define) {
    T2IC *ic = IC;
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(SA);
        JSShape *old = p->shape;
        if (likely(old == ic->way.shape)) {
            JSShape *next = ic->way.next_shape;
            if (likely(!next)) {
                *(JSValue *)((char *)p->prop + ic->way.offset) = SB;
                NEXT;
            }
            if (likely((T2_FLAGS_OF(p) & (T2_IS_EXTENSIBLE | T2_IS_PROTOTYPE)) == T2_IS_EXTENSIBLE && next->prop_size == old->prop_size)) {
                p->prop[next->prop_count - 1].u.value = SB;
                JS_REF_COUNT_INC(next);
                p->shape = next;
                JS_REF_COUNT_DEC(old);
                NEXT;
            }
        }
    }
    if (unlikely(FAR(t2_far_define)(ctx, sf, &SA, &SB, ic))) THROW;
    NEXT;
}
T2_OP(get_var) {
    T2IC *ic = IC;
    if (likely(JS_VALUE_GET_OBJ(ctx->global_obj)->shape == ic->way.shape) && likely(JS_VALUE_GET_OBJ(ctx->global_var_obj)->shape == ic->way.next_shape)) {
        JSValue *at = ic->way.holder ? (JSValue *)ic->way.holder
                                        : (JSValue *)((char *)JS_VALUE_GET_OBJ(ctx->global_obj)->prop + ic->way.offset);
        SD = js_dup(*at);
        NEXT;
    }
    if (unlikely(FAR(t2_far_get_var)(ctx, sf, &SD, ic, B))) THROW;
    NEXT;
}
T2_OP(element) {
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(SA);
        if (likely(T2_TAG(SB) == JS_TAG_INT)) {
            uint32_t index = T2_INT(SB);
            if (likely(p->class_id == JS_CLASS_ARRAY && index < p->u.array.count)) {
                JSValue v = js_dup(p->u.array.u.values[index]);
                if (OWNED_A) FREE(SA);
                SD = v;
                NEXT;
            }
        } else if (likely(t2_can_be_name(SB))) {
            const T2Known *known = t2_known(ctx->rt, p->shape, JS_VALUE_GET_PTR(SB));
            if (likely(t2_is_known(known, p->shape, JS_VALUE_GET_PTR(SB)))) {
                const JSValue *at = t2_found_at(known->holder, known->offset, p);
                if (OWNED_B) FREE(SB);
                JSValue v = js_dup(*at);
                if (OWNED_A) FREE(SA);
                SD = v;
                NEXT;
            }
        }
    }
    if (unlikely(FAR(t2_far_element)(ctx, sf, &SA, &SB, &SD, X, PTR))) THROW;
    NEXT;
}
/// `list[i]` with a list that is a captured variable and a number or a name that is one of the function: the list is read where it is, without a count and
/// without a place on the stack. Anything else, a variable that may be unborn too, goes the way through C.
#undef T2_REF_ELEMENT
#define T2_REF_ELEMENT(WAY) { \
    JSValue list = *REF->pvalue; \
    if (likely(T2_TAG(list) == JS_TAG_OBJECT)) { \
        JSObject *p = JS_VALUE_GET_OBJ(list); \
        if (likely(T2_TAG(SA) == JS_TAG_INT)) { \
            uint32_t index = T2_INT(SA); \
            if (likely(p->class_id == JS_CLASS_ARRAY && index < p->u.array.count)) { const JSValue *at = &p->u.array.u.values[index]; WAY } \
        } else if (likely(t2_can_be_name(SA))) { \
            const T2Known *known = t2_known(ctx->rt, p->shape, JS_VALUE_GET_PTR(SA)); \
            if (likely(t2_is_known(known, p->shape, JS_VALUE_GET_PTR(SA)))) { const JSValue *at = t2_found_at(known->holder, known->offset, p); WAY } \
        } \
    } \
}
T2_OP(ref_element) {
    T2_REF_ELEMENT(SD = js_dup(*at); NEXT;)
    if (unlikely(FAR(t2_far_element)(ctx, sf, REF->pvalue, &SA, &SD, X, PTR))) THROW;
    NEXT;
}
/// ... and only asked whether it is `null`.
T2_OP(jref_element_null) {
    T2_REF_ELEMENT(if (T2_TAG(*at) == JS_TAG_NULL) JUMP; NEXT;)
    int r = FAR(t2_far_element_null)(ctx, sf, REF->pvalue, &SA, X, PTR);
    if (unlikely(r < 0)) THROW;
    if (r) JUMP;
    NEXT;
}
T2_OP(jnref_element_null) {
    T2_REF_ELEMENT(if (T2_TAG(*at) != JS_TAG_NULL) JUMP; NEXT;)
    int r = FAR(t2_far_element_null)(ctx, sf, REF->pvalue, &SA, X, PTR);
    if (unlikely(r < 0)) THROW;
    if (!r) JUMP;
    NEXT;
}
T2_OP(set_element) {
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(SA);
        if (likely(T2_TAG(SB) == JS_TAG_INT)) {
            uint32_t index = T2_INT(SB);
            if (likely(p->class_id == JS_CLASS_ARRAY && index < p->u.array.count)) {
                JSValue old = p->u.array.u.values[index];
                p->u.array.u.values[index] = SD;
                FREE(old);
                if (OWNED_A) FREE(SA);
                NEXT;
            }
        } else if (likely(t2_can_be_name(SB))) {
            const void *writes = (char *)JS_VALUE_GET_PTR(SB) + T2_WRITE;
            const T2Known *known = t2_known(ctx->rt, p->shape, writes);
            if (likely(t2_is_known(known, p->shape, writes) && !known->holder)) {
                JSValue *at = (JSValue *)t2_found_at(NULL, known->offset, p), old = *at;
                *at = SD;
                FREE(old);
                if (X & T2_X_OWNS_B) FREE(SB);
                if (OWNED_A) FREE(SA);
                NEXT;
            }
        }
    }
    if (unlikely(FAR(t2_far_set_element)(ctx, sf, &SA, &SB, &SD, X, PTR))) THROW;
    NEXT;
}

/// `object.#name`. The name is a value, because each evaluation of a class makes a new one. So a place says where one name lies in one layout and both are compared. Only
/// the object itself is asked: a private name is never looked for in a prototype, and an entry of the table with a holder says that there is none.
/// The layout of the object holds the name as well, so letting go of the operand frees nothing.
#undef T2_LET_GO_OF_NAME
#define T2_LET_GO_OF_NAME do { if (X & T2_X_OWNS_B) JS_REF_COUNT_DEC(JS_VALUE_GET_PTR(SB)); } while (0)
T2_OP(private_get) {
    T2IC *ic = IC;
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(SA);
        const void *name = JS_VALUE_GET_PTR(SB);
        uint32_t offset;
        if (likely(p->shape == ic->way.shape) && likely(name == ic->key)) {
            offset = ic->way.offset;
        } else {
            const T2Known *known = t2_known(ctx->rt, p->shape, name);
            if (unlikely(!t2_is_known(known, p->shape, name)) || unlikely(known->holder != NULL) || unlikely(!--ic->patience)) goto in_c;
            offset = known->offset;
        }
        JSValue v = js_dup(*t2_found_at(NULL, offset, p));
        T2_LET_GO_OF_NAME;
        if (OWNED_A) FREE(SA);
        SD = v;
        NEXT;
    }
in_c:
    if (unlikely(FAR(t2_far_private_get)(ctx, sf, &SA, &SB, &SD, X, ic))) THROW;
    NEXT;
}
/// `object.#name = value`, the value lies at `SD`.
T2_OP(private_set) {
    T2IC *ic = IC;
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(SA);
        if (likely(p->shape == ic->way.shape) && likely(JS_VALUE_GET_PTR(SB) == ic->key)) {
            JSValue *at = (JSValue *)t2_found_at(NULL, ic->way.offset, p), old = *at;
            *at = SD;
            T2_LET_GO_OF_NAME;
            FREE(old);
            if (OWNED_A) FREE(SA);
            NEXT;
        }
    }
    if (unlikely(FAR(t2_far_private_set)(ctx, sf, &SA, &SB, &SD, X, ic))) THROW;
    NEXT;
}
/// Gives an object, which stays where it is, the field `SB` with the value `SD`.
T2_OP(private_define) {
    T2IC *ic = IC;
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *p = JS_VALUE_GET_OBJ(SA);
        JSShape *old = p->shape;
        if (likely(old == ic->way.shape) && likely(JS_VALUE_GET_PTR(SB) == ic->key)) {
            JSShape *next = ic->way.next_shape;
            if (likely((T2_FLAGS_OF(p) & (T2_IS_EXTENSIBLE | T2_IS_PROTOTYPE)) == T2_IS_EXTENSIBLE && next->prop_size == old->prop_size)) {
                p->prop[next->prop_count - 1].u.value = SD;
                JS_REF_COUNT_INC(next);
                p->shape = next;
                JS_REF_COUNT_DEC(old);
                T2_LET_GO_OF_NAME;
                NEXT;
            }
        }
    }
    if (unlikely(FAR(t2_far_private_define)(ctx, sf, &SA, &SB, &SD, X, ic))) THROW;
    NEXT;
}
/// The mark that a class gives to the objects that have its private methods. It lies on the object `SA`, where the class has its methods, which holds it: the mark is only lent.
T2_OP(private_mark) {
    T2IC *ic = IC;
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT)) {
        JSObject *home = JS_VALUE_GET_OBJ(SA);
        if (likely(home->shape == ic->way.shape)) {
            JSValue mark = *t2_found_at(NULL, ic->way.offset, home);
            if (OWNED_A) FREE(SA);
            SD = mark;
            NEXT;
        }
    }
    if (unlikely(FAR(t2_far_private_mark)(ctx, sf, &SA, &SD, X, ic))) THROW;
    NEXT;
}
/// Whether the object `SA` has the private methods of the class that the function `SB` belongs to. Both stay. The place knows the layout of the object, that of the
/// object on which the class has its methods, where the mark of the class lies there, and the mark.
T2_OP(private_brand) {
    T2IC *ic = IC;
    if (likely(T2_TAG(SA) == JS_TAG_OBJECT) && likely(T2_TAG(SB) == JS_TAG_OBJECT)) {
        JSObject *function = JS_VALUE_GET_OBJ(SB);
        if (likely(function->class_id == JS_CLASS_BYTECODE_FUNCTION) && likely(JS_VALUE_GET_OBJ(SA)->shape == ic->way.shape)) {
            JSObject *home = function->u.func.home_object;
            if (likely(home != NULL) && likely(home->shape == ic->way.next_shape) && likely(JS_VALUE_GET_PTR(*t2_found_at(NULL, ic->way.offset, home)) == ic->key)) NEXT;
        }
    }
    if (unlikely(FAR(t2_far_private_brand)(ctx, sf, &SA, &SB, ic))) THROW;
    NEXT;
}

T2_OP(call) { if (unlikely(FAR(t2_far_call)(ctx, sf, &SA, B, PTR))) THROW; NEXT; }
T2_OP(call_method) { if (unlikely(FAR(t2_far_call_method)(ctx, sf, &SA, B, PTR))) THROW; NEXT; }
/// `Object.getPrototypeOf(value)` without a call. The name of the function has only led here, its number says what it is. If one of the values
/// would die, the call does it all.
T2_OP(prototype_of) {
    JSValue *at = &SA;
    if (likely(T2_ANSWERS(at[-1], T2_PROTOTYPE_OF) && T2_TAG(at[-2]) == JS_TAG_OBJECT && T2_TAG(at[0]) == JS_TAG_OBJECT)
        && likely(JS_VALUE_GET_OBJ(at[0])->class_id != JS_CLASS_PROXY) && likely(t2_let_go_of_all(at - 2, 3))) {
        JSObject *proto = JS_VALUE_GET_OBJ(at[0])->shape->proto;
        if (likely(proto)) { JS_REF_COUNT_INC(proto); at[-2] = JS_MKPTR(JS_TAG_OBJECT, proto); } else { at[-2] = JS_NULL; }
        NEXT;
    }
    if (unlikely(FAR(t2_far_call_method)(ctx, sf, &SA, B, PTR))) THROW;
    NEXT;
}
/// `Object.prototype.hasOwnProperty.call(value, key)` without a call, if the table knows what the key leads to in the shape of the value. Then
/// the shape alone says whether the property is the value's own: such an entry has no holder. The empty instructions keep the compiler from
/// holding all four values in registers, of which there are not enough.
T2_OP(has_own) {
    JSValue *at = &SA;
    if (likely(T2_ANSWERS(at[-1], T2_CALL) && T2_ANSWERS(at[-2], T2_HAS_OWN) && T2_TAG(at[0]) == JS_TAG_OBJECT && t2_can_be_name(at[1]))) {
        JSShape *shape = JS_VALUE_GET_OBJ(at[0])->shape;
        const T2Known *known = t2_known(ctx->rt, shape, JS_VALUE_GET_PTR(at[1]));
        bool is_known = t2_is_known(known, shape, JS_VALUE_GET_PTR(at[1])), is_own = !(known->atom & T2_ABSENT) && !known->holder;
        __asm__("" : : : "memory");
        if (likely(is_known) && likely(t2_let_go_of_all(at - 2, 4))) {
            at[-2] = js_bool(is_own);
            NEXT;
        }
    }
    if (unlikely(FAR(t2_far_call_method)(ctx, sf, &SA, B, PTR))) THROW;
    NEXT;
}
T2_OP(construct) { if (unlikely(FAR(t2_far_construct)(ctx, sf, &SA, B, PTR))) THROW; NEXT; }
T2_OP(return) { return SA; }
T2_OP(return_dup) { return js_dup(SA); }
T2_OP(return_imm) { return JS_MKVAL(B, A); }
T2_OP(return_undefined) { return JS_UNDEFINED; }
T2_OP(suspend) { sf->cur_pc = PTR; sf->cur_sp = &SA; return JS_MKVAL(D, B); }
T2_OP(leave) { return FAR(t2_leave)(sf, &SA, PTR); }
T2_OP(ret) {
    const uint64_t *to = FAR(t2_return_from_finally)(sf, SA);
    if (unlikely(!to)) return FAR(t2_leave)(sf, &SA + 1, PTR);
    T2_CONTINUE(to);
}
T2_OP(raise) { FAR(t2_raise)(ctx, sf, SA, PTR); THROW; }
T2_OP(catch) { SD = JS_NewCatchOffset(ctx, A); NEXT; }

T2_OP(this) { SD = js_dup(sf->t2_this); NEXT; }
T2_OP(close_loc) { if (unlikely(*(JSVarRef **)((char *)sf->var_refs + (uint32_t)D) != NULL) && unlikely(CALL_HELPER)) THROW; NEXT; }
T2_OP(helper) { if (unlikely(CALL_HELPER)) THROW; NEXT; }
T2_OP(object_from) { if (unlikely(FAR(t2_far_object_from)(ctx, &SA, &SD, IC))) THROW; NEXT; }
T2_OP(literal) { if (unlikely(FAR(t2_far_literal)(ctx, &SD, IC))) THROW; NEXT; }
T2_OP(new_object) { if (unlikely(FAR(t2_far_object)(ctx, sf, &SD, PTR))) THROW; NEXT; }
#undef T2_NEXT_OF_LIST
#define T2_NEXT_OF_LIST(FOUND, ASKED) \
    JSValue *sp = &SA; \
    JSValue *rec = sp + B; \
    if (likely(T2_TAG(rec[1]) == JS_TAG_UNINITIALIZED)) { \
        JSObject *list = JS_VALUE_GET_OBJ(rec[0]); \
        uint32_t idx = (uint32_t)T2_INT(rec[1]); \
        if (likely(idx < list->u.array.count && T2_TAG(list->prop[0].u.value) == JS_TAG_INT)) { \
            uint32_t len = (uint32_t)T2_INT(list->prop[0].u.value); \
            if (likely(idx < len)) { \
                rec[1] = JS_MKVAL(JS_TAG_UNINITIALIZED, idx + 1); \
                sp[0] = js_dup(list->u.array.u.values[idx]); \
                FOUND; \
            } \
        } \
    } \
    int r = FAR(t2_for_of_next)(ctx, sf, sp, B, PTR); \
    if (unlikely(r < 0)) THROW; \
    ASKED

T2_OP(for_of_next) { T2_NEXT_OF_LIST(sp[1] = JS_FALSE; NEXT, NEXT); }
/// The same with the jump behind it, which asks whether the list is at its end. The answer is not kept.
T2_OP(jdone) { T2_NEXT_OF_LIST(NEXT, if (T2_INT(sp[1])) JUMP; NEXT); }
T2_OP(jndone) { T2_NEXT_OF_LIST(JUMP, if (!T2_INT(sp[1])) JUMP; NEXT); }
T2_OP(increment) {
    if (likely(T2_TAG(SA) == JS_TAG_INT)) { int32_t r; if (likely(!__builtin_add_overflow(T2_INT(SA), B, &r))) { SA = js_int32(r); NEXT; } }
    if (unlikely(FAR(t2_increment_slow)(ctx, sf, &SA, B, PTR))) THROW;
    NEXT;
}
/// Questions about two values: the answer goes on the stack, or a jump follows that needs nothing else.
#undef T2_QUESTION
#define T2_QUESTION(name, ASK) \
    T2_OP(name) { ASK(SD = js_bool(r); NEXT); } \
    T2_OP(j##name) { ASK(if (r) JUMP; NEXT); } \
    T2_OP(jn##name) { ASK(if (!r) JUMP; NEXT); }

#undef T2_ASK_IN
#define T2_ASK_IN(ANSWER) \
    JSValue left = SA, right = SB; \
    if (likely(T2_TAG(right) == JS_TAG_OBJECT && t2_can_be_name(left))) { \
        JSShape *shape = JS_VALUE_GET_OBJ(right)->shape; \
        const T2Known *known = t2_known(ctx->rt, shape, JS_VALUE_GET_PTR(left)); \
        if (likely(t2_is_known(known, shape, JS_VALUE_GET_PTR(left)))) { \
            bool r = !(known->atom & T2_ABSENT); \
            if (OWNED_A) FREE(left); \
            if (OWNED_B) FREE(SB); \
            ANSWER; \
        } \
    } \
    int r = FAR(t2_in)(ctx, sf, &SA, &SB, X, PTR); \
    if (unlikely(r < 0)) THROW; \
    ANSWER
T2_QUESTION(in, T2_ASK_IN)

#undef T2_ASK_INSTANCEOF
#define T2_ASK_INSTANCEOF(ANSWER) \
    T2IC *ic = IC; \
    JSValue left = SA, right = SB; \
    if (likely(T2_TAG(right) == JS_TAG_OBJECT)) { \
        JSObject *type = JS_VALUE_GET_OBJ(right); \
        uint32_t offset = ic->way.offset; \
        if (unlikely(type->shape != ic->way.shape)) { \
            const T2Known *known = t2_known(ctx->rt, type->shape, T2_CLASS_KEY); \
            if (unlikely(!t2_is_known(known, type->shape, T2_CLASS_KEY)) || unlikely(!--ic->patience)) goto general; \
            offset = known->offset; \
        } \
        if (likely(offset >> 16 == type->class_id)) { \
            JSValue wanted = *(JSValue *)((char *)type->prop + (offset & 0xffff)); \
            if (likely(T2_TAG(wanted) == JS_TAG_OBJECT)) { \
                bool r = false; \
                if (T2_TAG(left) == JS_TAG_OBJECT) { \
                    JSObject *p = JS_VALUE_GET_OBJ(left), *next; \
                    while (!r && (next = p->shape->proto)) { \
                        p = next; \
                        r = p == JS_VALUE_GET_OBJ(wanted); \
                    } \
                    if (unlikely(!r && p->class_id == JS_CLASS_PROXY)) goto general; \
                } \
                if (OWNED_A) FREE(left); \
                if (OWNED_B) FREE(SB); \
                ANSWER; \
            } \
        } \
    } \
general:; \
    int r = FAR(t2_instanceof)(ctx, sf, &SA, &SB, X, ic); \
    if (unlikely(r < 0)) THROW; \
    ANSWER
T2_QUESTION(instanceof, T2_ASK_INSTANCEOF)

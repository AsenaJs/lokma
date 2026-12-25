/// What the machine code of t2_stencils.h knows about the engine: where fields lie, and numbers that are part of it. stencils.ts writes the
/// value of each line into t2_stencils.h, and an engine that says otherwise does not compile. An operation of t2_ops.h that uses more of the
/// engine needs a line more.
/// Flags are bit fields, and `offsetof` says nothing about those. So the operations read them with these masks, and t2_check_flags() asks
/// the compiler whether the engine still has them there. Those of an object lie in the 16 bits before its class. The length of a text lies
/// in the first 32 bits, what kind of name it is, if it is one, at the end of the next 32. An operation that reads one more flag needs a
/// mask here and a line there.
#ifndef T2_MASKS
#define T2_MASKS
#define T2_FLAGS_AT (offsetof(JSObject, class_id) - sizeof(uint16_t))
#define T2_FLAGS_OF(object) (*(const uint16_t *)((const char *)(object) + T2_FLAGS_AT))
#define T2_IS_PROTOTYPE 0x0001
#define T2_IS_EXTENSIBLE 0x0002
#define T2_IS_HTMLDDA 0x0100
#define T2_LENGTH_OF(text) (*(const uint32_t *)(text) & T2_LENGTH)
#define T2_LENGTH 0x7fffffff
#define T2_NAME_AT sizeof(uint32_t)
#define T2_NAME 0xc0000000u
#define T2_TEXT_NAME 0x40000000u
#define T2_IS_NAME(text) ((*(const uint32_t *)((const char *)(text) + T2_NAME_AT) & T2_NAME) == T2_TEXT_NAME)
#endif

#define T2_LAYOUT(X) \
    X(T2_FLAGS_AT) X(T2_IS_PROTOTYPE) X(T2_IS_EXTENSIBLE) X(T2_IS_HTMLDDA) X(T2_LENGTH) X(T2_NAME_AT) X(T2_NAME) X(T2_TEXT_NAME) \
    X(sizeof(JSValue)) \
    X(offsetof(JSValue, u)) \
    X(offsetof(JSValue, tag)) \
    X(offsetof(JSMallocBlockHeader, user_data)) \
    X(offsetof(JSMallocBlockHeader, ref_count)) \
    X(sizeof(((JSMallocBlockHeader *)0)->ref_count)) \
    X(sizeof(JSProperty)) \
    X(offsetof(JSProperty, u.value)) \
    X(offsetof(JSObject, class_id)) \
    X(sizeof(((JSObject *)0)->class_id)) \
    X(offsetof(JSObject, shape)) \
    X(offsetof(JSObject, prop)) \
    X(offsetof(JSObject, u.array.count)) \
    X(offsetof(JSObject, u.array.u.values)) \
    X(offsetof(JSVarRef, pvalue)) \
    X(offsetof(JSContext, interrupt_counter)) \
    X(offsetof(JSContext, global_obj)) \
    X(offsetof(JSContext, global_var_obj)) \
    X(offsetof(JSStackFrame, cur_pc)) \
    X(offsetof(JSStackFrame, cur_sp)) \
    X(offsetof(JSStackFrame, closure_refs)) \
    X(offsetof(JSStackFrame, var_refs)) \
    X(offsetof(JSStackFrame, t2_this)) \
    X(offsetof(T2IC, way)) \
    X(offsetof(T2Question, stamp)) \
    X(offsetof(T2Question, func)) \
    X(offsetof(T2Question, second)) \
    X(offsetof(T2Question, ref)) \
    X(offsetof(T2Question, seen_bits)) \
    X(offsetof(T2Question, seen_tag)) \
    X(offsetof(T2Question, second_at)) \
    X(offsetof(T2Question, hits)) \
    X(offsetof(T2Question, waits)) \
    X(offsetof(T2Question, nothing)) \
    X(offsetof(T2Question, kinds)) \
    X(T2_KINDS) \
    X(offsetof(T2Way, shape)) \
    X(offsetof(T2Way, holder)) \
    X(offsetof(T2Way, next_shape)) \
    X(offsetof(T2Way, offset)) \
    X(sizeof(T2Known)) \
    X(offsetof(T2Known, shape)) \
    X(offsetof(T2Known, holder)) \
    X(offsetof(T2Known, key)) \
    X(offsetof(T2Known, offset)) \
    X(offsetof(T2Known, atom)) \
    X(T2_LOOKUPS) \
    X(offsetof(JSContext, rt)) \
    X(offsetof(JSRuntime, t2_lookups)) \
    X(offsetof(JSRuntime, t2_changed)) \
    X(offsetof(JSShape, proto)) \
    X(offsetof(JSShape, prop_size)) \
    X(offsetof(JSShape, prop_count)) \
    X(offsetof(JSObject, u.cfunc.t2_answer)) X(JS_CLASS_C_FUNCTION) X(T2_PROTOTYPE_OF) X(T2_CALL) X(T2_HAS_OWN) \
    X(offsetof(JSContext, class_proto)) \
    X(offsetof(JSString, hash_next)) \
    X(JS_CLASS_STRING) \
    X(JS_CLASS_PROXY) \
    X(JS_TAG_SYMBOL) \
    X(JS_CLASS_ARRAY) \
    X(JS_TAG_FIRST) X(JS_TAG_STRING) X(JS_TAG_STRING_ROPE) X(JS_TAG_OBJECT) X(JS_TAG_INT) X(JS_TAG_BOOL) X(JS_TAG_NULL) \
    X(JS_TAG_UNDEFINED) X(JS_TAG_UNINITIALIZED) X(JS_TAG_CATCH_OFFSET) X(JS_TAG_EXCEPTION) X(JS_TAG_FLOAT64) \
    X(OP_add) X(OP_sub) X(OP_mul) X(OP_div) X(OP_mod) X(OP_pow) X(OP_and) X(OP_or) X(OP_xor) X(OP_shl) X(OP_sar) X(OP_shr) \
    X(OP_lt) X(OP_lte) X(OP_gt) X(OP_gte) X(OP_eq) X(OP_strict_eq)

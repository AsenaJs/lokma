/// What of `core/head.c` touches no layout: one body for both cores. It asks for the rest through functions that each core has its own of.

static inline JSValueConst *vc(JSValue *vals)
{
    return (JSValueConst *)vals;
}

static inline JSValue unsafe_unconst(JSValueConst v)
{
#ifdef JS_CHECK_JSVALUE
    return (JSValue)v;
#else
    return v;
#endif
}

static inline JSValueConst safe_const(JSValue v)
{
#ifdef JS_CHECK_JSVALUE
    return (JSValueConst)v;
#else
    return v;
#endif
}

static inline bool is_builtin_name(const char *name)
{
    return (uintptr_t)name - (uintptr_t)builtin < JS_ATOM_END;
}

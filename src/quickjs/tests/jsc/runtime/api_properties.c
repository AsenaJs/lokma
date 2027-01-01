/// Unit tests for JSAPIProperties.c against the landed JSC property, structure, indexed-element, and value runtime.
/// Minimal stand-ins stand in only for the unlanded JSAPI/engine glue (#590/#685).
#include "JSGlobalObject.h"
#include "doors.h"
#include "Interpreter.h"
#include "JSString.h"
#include "JSBoundFunction.h"
#include "JSFunction.h"
#include "JSArrayBufferView.h"
#include "PropertyAtoms.h"
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    test_atom_zero = 0,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END,
};

typedef enum {
    JS_AUTOINIT_ID_PROTOTYPE,
    JS_AUTOINIT_ID_MODULE_NS,
    JS_AUTOINIT_ID_PROP,
    JS_AUTOINIT_ID_BYTECODE,
    JS_AUTOINIT_ID_HOST,
    JS_AUTOINIT_ID_BOUND,
} JSAutoInitIDEnum;

enum {
    JS_BUILTIN_ARRAY_FROMASYNC = 1,
    JS_BUILTIN_ITERATOR_ZIP,
    JS_BUILTIN_ITERATOR_ZIP_KEYED,
};

typedef enum {
    JS_ATOM_KIND_STRING,
    JS_ATOM_KIND_SYMBOL,
    JS_ATOM_KIND_PRIVATE,
} JSAtomKindEnum;

typedef struct JSShape JSShape;
typedef struct JSProperty JSProperty;

static inline bool __JS_AtomIsTaggedInt(JSAtom v) { return (v & JSAtom_tagInt) != 0; }
static inline JSAtom __JS_AtomFromUInt32(uint32_t v) { return v | JSAtom_tagInt; }
static inline uint32_t __JS_AtomToUInt32(JSAtom atom) { return atom & ~JSAtom_tagInt; }

uintptr_t structureIDBase;

enum {
    TEST_MAX_ATOMS = JS_ATOM_END + 256,
    TEST_SLOT_BYTES = 160,
    TEST_SLOTS_PER_BLOCK = 96,
    TEST_NUM_BLOCKS = 8,
    TEST_MAX_CELLS = TEST_SLOTS_PER_BLOCK * TEST_NUM_BLOCKS,
    TEST_MAX_ALLOCS = 1024,
};

typedef struct TestAtom {
    char *text;
    JSAtomKindEnum kind;
    int refcount;
    bool is_index;
    uint32_t index_val;
    int is_numeric;
} TestAtom;

typedef struct TestAlloc {
    void *ptr;
} TestAlloc;

typedef struct TestCellSlot {
    alignas(16) uint8_t storage[TEST_SLOT_BYTES];
} TestCellSlot;

typedef union TestBlock {
    struct {
        MarkedBlockHeader header;
        alignas(16) TestCellSlot slots[TEST_SLOTS_PER_BLOCK];
    };
    uint8_t page[blockSize];
} TestBlock;

_Static_assert(sizeof(TestBlock) == blockSize, "TestBlock matches MarkedBlock size");

static alignas(blockSize) TestBlock test_block_pool[TEST_NUM_BLOCKS * 2];
static TestBlock *test_blocks;
static MarkedSpace test_marked_space;
static Subspace test_subspace;
static VM test_vm;
static JSGlobalObject test_realm;
static JSGlobalObject test_other_realm;

static TestAtom test_atoms[TEST_MAX_ATOMS];
static uint32_t test_next_atom = JS_ATOM_END;
static uint32_t test_next_cell = 0;
static TestAlloc test_allocs[TEST_MAX_ALLOCS];
static uint32_t test_alloc_count = 0;

static char test_last_error[256];
static bool test_strict_mode = false;
static bool test_stack_overflow = false;
static bool test_poll_interrupt = false;
static int test_poll_round_stop_at = -1;
static int test_poll_round_calls = 0;
static bool test_fail_atom_uint32 = false;
static const char *test_fail_static_name = NULL;
static bool test_null_object_string = false;
static int test_atom_is_numeric_err = 0;
static bool test_view_resizable = false;
static int test_custom_call_count = 0;
static JSValue test_custom_call_func = ValueUndefined;
static JSValue test_custom_call_this = ValueUndefined;
static int test_custom_call_argc = 0;
static JSValue test_custom_call_arg0 = ValueUndefined;
static JSValue test_custom_call_return = ValueFalse;
static int test_value_to_atom_calls = 0;
static int test_atom_is_array_index_calls = 0;
static int test_parse_index_calls = 0;
static JSAtom test_last_not_an_object_atom = JS_ATOM_NULL;
static int test_late_calls = 0;
static int test_late_bytecode_calls = 0;
static JSContext *test_last_bytecode_ctx = NULL;
static bool test_helper_proto_ready = false;
static bool test_bytecode_saw_helper_proto = false;
static int test_getter_calls = 0;
static JSValue test_last_getter_this = ValueUndefined;
static int test_setter_calls = 0;
static JSValue test_last_setter_val = ValueUndefined;
static bool test_fail_array_create = false;
static JSValue test_proto_number = ValueNull;
static JSValue test_proto_string = ValueNull;
static JSValue test_proto_bool = ValueNull;

static void *test_track(void *p)
{
    assert(test_alloc_count < TEST_MAX_ALLOCS);
    test_allocs[test_alloc_count++].ptr = p;
    return p;
}

static void *test_alloc_cell(size_t bytes)
{
    assert(bytes <= sizeof(TestCellSlot));
    assert(test_next_cell < TEST_MAX_CELLS);
    uint32_t idx = test_next_cell++;
    void *p = &test_blocks[idx / TEST_SLOTS_PER_BLOCK].slots[idx % TEST_SLOTS_PER_BLOCK];
    memset(p, 0xaa, sizeof(TestCellSlot));
    memset(p, 0, bytes);
    return p;
}

static void test_clear_error(JSContext *ctx)
{
    ctx->rt->fields.exception = NULL;
    test_last_error[0] = '\0';
}

static JSValue test_set_error(JSContext *ctx, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(test_last_error, sizeof test_last_error, fmt, ap);
    va_end(ap);
    ctx->rt->fields.exception = (JSCell *)(uintptr_t)1;
    return JS_EXCEPTION;
}

static void test_init_builtin_atoms(void)
{
    static const char *const names[] = {
        NULL,
#define DEF(name, str) str,
#include "quickjs-atom.h"
#undef DEF
    };
    for (uint32_t i = 1; i < JS_ATOM_END; i++) {
        test_atoms[i].text = (char *)names[i];
        test_atoms[i].kind = strncmp(names[i], "Symbol.", 7) == 0 ? JS_ATOM_KIND_SYMBOL : JS_ATOM_KIND_STRING;
        test_atoms[i].refcount = 1;
    }
}

static bool test_parse_u32(const char *s, uint32_t *out)
{
    if (!s || !s[0])
        return false;
    if (s[0] == '0' && s[1] != '\0')
        return false;
    uint64_t v = 0;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9')
            return false;
        v = v * 10 + (uint64_t)(*p - '0');
        if (v > MAX_ARRAY_INDEX)
            return false;
    }
    *out = (uint32_t)v;
    return true;
}

static JSAtom test_intern_atom(const char *text, JSAtomKindEnum kind)
{
    if (kind == JS_ATOM_KIND_STRING) {
        uint32_t idx;
        if (test_parse_u32(text, &idx) && idx <= INT32_MAX)
            return __JS_AtomFromUInt32(idx);
    }
    for (uint32_t i = 1; i < test_next_atom; i++) {
        if (test_atoms[i].text && test_atoms[i].kind == kind && strcmp(test_atoms[i].text, text) == 0) {
            test_atoms[i].refcount++;
            return i;
        }
    }
    assert(test_next_atom < TEST_MAX_ATOMS);
    uint32_t id = test_next_atom++;
    size_t len = strlen(text);
    char *copy = malloc(len + 1);
    memcpy(copy, text, len + 1);
    test_track(copy);
    test_atoms[id].text = copy;
    test_atoms[id].kind = kind;
    test_atoms[id].refcount = 1;
    test_atoms[id].is_index = kind == JS_ATOM_KIND_STRING && test_parse_u32(text, &test_atoms[id].index_val);
    test_atoms[id].is_numeric = test_atoms[id].is_index ? 1 : 0;
    return id;
}

static JSAtom test_intern_numeric(const char *text)
{
    JSAtom a = test_intern_atom(text, JS_ATOM_KIND_STRING);
    if (!__JS_AtomIsTaggedInt(a))
        test_atoms[a].is_numeric = 1;
    return a;
}

static const char *test_atom_text(JSAtom atom, char buf[32])
{
    if (__JS_AtomIsTaggedInt(atom)) {
        snprintf(buf, 32, "%u", __JS_AtomToUInt32(atom));
        return buf;
    }
    if (atom > 0 && atom < test_next_atom && test_atoms[atom].text)
        return test_atoms[atom].text;
    return "<null>";
}

static JSValue js_dup(JSValueConst v) { return (JSValue)v; }
void JS_FreeValue(JSContext *ctx, JSValue v) { (void)ctx, (void)v; }
static JSValue js_int32(int32_t v) { return JSValue_fromInt32(v); }
static JSValue js_int64(int64_t v) { return v >= INT32_MIN && v <= INT32_MAX ? JSValue_fromInt32((int32_t)v) : JSValue_fromDouble((double)v); }
static JSValue js_float64(double v) { return JSValue_fromDouble(v); }
static JSValue js_bool(bool v) { return v ? ValueTrue : ValueFalse; }
bool JS_HasException(JSContext *ctx) { return ctx->rt->fields.exception != NULL; }
JSValue js_exception_get(const VM *rt) { return rt->fields.exception ? JSValue_fromCell(rt->fields.exception) : ValueUndefined; }

static bool is_strict_mode(JSContext *ctx) { (void)ctx; return test_strict_mode; }
static bool js_check_stack_overflow(JSRuntime *rt, size_t alloca_size) { (void)rt, (void)alloca_size; return test_stack_overflow; }
static bool js_poll_interrupts(JSContext *ctx)
{
    if (!test_poll_interrupt)
        return false;
    test_set_error(ctx, "interrupted");
    return true;
}
static bool js_poll_round(JSContext *ctx, uint32_t i)
{
    test_poll_round_calls++;
    if (test_poll_round_stop_at >= 0 && (int)i >= test_poll_round_stop_at) {
        test_set_error(ctx, "poll interrupted at %u", i);
        return true;
    }
    return false;
}
bool js_view_may_change_length(const JSObject *p) { (void)p; return test_view_resizable; }

JSValue JS_ThrowTypeError(JSContext *ctx, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(test_last_error, sizeof test_last_error, fmt, ap);
    va_end(ap);
    ctx->rt->fields.exception = (JSCell *)(uintptr_t)1;
    return JS_EXCEPTION;
}
static int JS_ThrowTypeErrorOrFalse(JSContext *ctx, int flags, const char *fmt, ...)
{
    if (!(flags & JS_PROP_THROW) && !((flags & JS_PROP_THROW_STRICT) && test_strict_mode))
        return false;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(test_last_error, sizeof test_last_error, fmt, ap);
    va_end(ap);
    ctx->rt->fields.exception = (JSCell *)(uintptr_t)1;
    return -1;
}
static JSValue JS_ThrowTypeErrorAtom(JSContext *ctx, const char *fmt, JSAtom atom)
{
    char buf[32];
    return test_set_error(ctx, fmt, test_atom_text(atom, buf));
}
static int JS_ThrowTypeErrorReadOnly(JSContext *ctx, int flags, JSAtom atom)
{
    char buf[32];
    return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempted to assign to readonly property '%s'", test_atom_text(atom, buf));
}
static JSValue JS_ThrowTypeErrorNotAnObject(JSContext *ctx) { return test_set_error(ctx, "not an object"); }
static JSValue JS_ThrowTypeErrorInvalidClass(JSContext *ctx, JSClassID class_id) { return test_set_error(ctx, "invalid class %u", class_id); }
static JSValue JS_ThrowReferenceErrorNotDefined(JSContext *ctx, JSAtom name)
{
    char buf[32];
    return test_set_error(ctx, "'%s' is not defined", test_atom_text(name, buf));
}
static JSValue JS_ThrowStackOverflow(JSContext *ctx) { return test_set_error(ctx, "stack overflow"); }
JSValue JS_ThrowOutOfMemory(JSContext *ctx) { return test_set_error(ctx, "out of memory"); }
static JSValue js_throw_not_an_object(JSContext *ctx, JSValueConst base, JSAtom name)
{
    char buf[32];
    test_last_not_an_object_atom = name;
    return test_set_error(ctx, "not an object (base=%s, prop=%s)", base == ValueNull ? "null" : "undefined", test_atom_text(name, buf));
}
static JSValue js_throw_invalid_right_side(JSContext *ctx, JSValueConst obj, const char *op, const char *reason)
{
    (void)obj;
    return test_set_error(ctx, "%s: %s", op, reason);
}
static bool js_key_of_nothing(JSContext *ctx, JSValueConst base, JSValueConst key)
{
    if (!js_is_object(key) || !JSValue_isUndefinedOrNull(base))
        return false;
    js_throw_not_an_object(ctx, base, JS_ATOM_NULL);
    return true;
}

JSAtom JS_NewAtomUInt32(JSContext *ctx, uint32_t n)
{
    if (n <= INT32_MAX)
        return __JS_AtomFromUInt32(n);
    if (test_fail_atom_uint32) {
        JS_ThrowOutOfMemory(ctx);
        return JS_ATOM_NULL;
    }
    char buf[32];
    snprintf(buf, sizeof buf, "%u", n);
    return test_intern_atom(buf, JS_ATOM_KIND_STRING);
}
static bool JS_AtomIsArrayIndex(JSContext *ctx, uint32_t *pval, JSAtom atom)
{
    (void)ctx;
    test_atom_is_array_index_calls++;
    if (__JS_AtomIsTaggedInt(atom)) {
        *pval = __JS_AtomToUInt32(atom);
        return true;
    }
    if (atom > 0 && atom < test_next_atom && test_atoms[atom].is_index) {
        *pval = test_atoms[atom].index_val;
        return true;
    }
    return false;
}
bool JSAtom_parseIndex(VM *vm, JSAtom name, uint32_t *index)
{
    (void)vm;
    test_parse_index_calls++;
    return JS_AtomIsArrayIndex(NULL, index, name);
}
static int JS_AtomIsNumericIndex(JSContext *ctx, JSAtom atom)
{
    if (test_atom_is_numeric_err) {
        test_set_error(ctx, "numeric index check failed");
        return -1;
    }
    if (__JS_AtomIsTaggedInt(atom))
        return 1;
    if (atom > 0 && atom < test_next_atom)
        return test_atoms[atom].is_numeric;
    return 0;
}
static JSAtomKindEnum JS_AtomGetKind(JSContext *ctx, JSAtom atom)
{
    (void)ctx;
    if (__JS_AtomIsTaggedInt(atom))
        return JS_ATOM_KIND_STRING;
    assert(atom > 0 && atom < test_next_atom);
    return test_atoms[atom].kind;
}
JSAtom JS_DupAtom(JSContext *ctx, JSAtom v)
{
    (void)ctx;
    if (!__JS_AtomIsTaggedInt(v) && v > 0 && v < test_next_atom)
        test_atoms[v].refcount++;
    return v;
}
JSAtom JS_DupAtomRT(VM *vm, JSAtom v) { (void)vm; return JS_DupAtom(NULL, v); }
void JS_FreeAtom(JSContext *ctx, JSAtom v)
{
    (void)ctx;
    if (!__JS_AtomIsTaggedInt(v) && v > 0 && v < test_next_atom) {
        assert(test_atoms[v].refcount > 0);
        test_atoms[v].refcount--;
    }
}
void JS_FreeAtomRT(JSRuntime *rt, JSAtom v) { (void)rt; JS_FreeAtom(NULL, v); }
JSAtom VM_atomForStaticName(VM *vm, const char *name)
{
    (void)vm;
    if (test_fail_static_name && strcmp(name, test_fail_static_name) == 0) {
        JS_ThrowOutOfMemory(&test_realm);
        return JS_ATOM_NULL;
    }
    if (strncmp(name, "[Symbol.", 8) == 0) {
        char buf[64];
        size_t len = strlen(name);
        if (len > 2 && name[len - 1] == ']') {
            size_t copy = len - 2 < sizeof buf - 1 ? len - 2 : sizeof buf - 1;
            memcpy(buf, name + 1, copy);
            buf[copy] = '\0';
            return test_intern_atom(buf, JS_ATOM_KIND_SYMBOL);
        }
    }
    return test_intern_atom(name, JS_ATOM_KIND_STRING);
}

typedef struct TestString {
    JSString base;
    StringImpl impl;
    char text[64];
} TestString;

static Structure *test_string_structure;
static Structure *test_symbol_structure;
static Structure *test_getter_setter_structure;
static Structure *test_native_exec_structure;
static Structure *test_func_exec_structure;
static Structure *test_unlinked_exec_structure;
static Structure *test_js_function_structure;
static Structure *test_cfunc_data_structure;
static Structure *test_bound_function_structure;
static Structure *test_error_structure;
static Structure *test_array_structure;
static Structure *test_typed_array_structure;
static Structure *test_module_ns_structure;
static Structure *test_proxy_structure;
static Structure *test_global_structure;
static Structure *test_string_obj_structure;
static Structure *test_host_structure;

static JSString *test_make_string(const char *text)
{
    TestString *s = test_alloc_cell(sizeof *s);
    JSCell_initialize(&s->base.cell, test_string_structure);
    size_t len = strlen(text);
    assert(len < sizeof s->text);
    memcpy(s->text, text, len + 1);
    s->impl.length = (uint32_t)len;
    s->base.fiber = (uintptr_t)&s->impl;
    return &s->base;
}

uint32_t string_rope_get_len(JSValue v)
{
    return JSString_length((const JSString *)(const void *)JSValue_asCell(v));
}

JSValue JSString_getIndex(JSGlobalObject *ctx, JSString *s, uint32_t index)
{
    (void)ctx;
    const TestString *ts = (const TestString *)(const void *)s;
    char buf[2] = { ts->text[index], '\0' };
    return JSValue_fromCell(test_make_string(buf));
}
bool JSCell_sameText(const JSCell *a, const JSCell *b)
{
    const TestString *sa = (const TestString *)(const void *)a;
    const TestString *sb = (const TestString *)(const void *)b;
    return strcmp(sa->text, sb->text) == 0;
}
JSString *JSAtom_toJSString(JSGlobalObject *ctx, JSAtom atom)
{
    (void)ctx;
    if (test_null_object_string && atom == JS_ATOM_Object)
        return NULL;
    char buf[32];
    return test_make_string(test_atom_text(atom, buf));
}
JSValue JS_AtomToString(JSContext *ctx, JSAtom atom)
{
    JSString *s = JSAtom_toJSString(ctx, atom);
    return s ? JSValue_fromCell(s) : JS_EXCEPTION;
}
JSValue JS_AtomToValue(JSContext *ctx, JSAtom atom)
{
    (void)ctx;
    if (atom > 0 && atom < test_next_atom && test_atoms[atom].kind == JS_ATOM_KIND_SYMBOL) {
        JSCell *sym = test_alloc_cell(sizeof(JSCell));
        JSCell_initialize(sym, test_symbol_structure);
        return JSValue_fromCell(sym);
    }
    return JS_AtomToString(ctx, atom);
}
const char *JS_ToCStringLen2(JSContext *ctx, size_t *plen, JSValueConst val, bool cesu8)
{
    (void)ctx, (void)cesu8;
    const TestString *s = (const TestString *)(const void *)JSValue_asCell(val);
    if (plen)
        *plen = strlen(s->text);
    return s->text;
}
void JS_FreeCString(JSContext *ctx, const char *ptr) { (void)ctx, (void)ptr; }

JSAtom JS_ValueToAtom(JSContext *ctx, JSValueConst val)
{
    (void)ctx;
    test_value_to_atom_calls++;
    if (JSValue_isInt32(val) && JSValue_asInt32(val) >= 0)
        return __JS_AtomFromUInt32((uint32_t)JSValue_asInt32(val));
    if (js_is_string(val)) {
        const TestString *s = (const TestString *)(const void *)JSValue_asCell(val);
        return test_intern_atom(s->text, JS_ATOM_KIND_STRING);
    }
    return JS_ATOM_NULL;
}

void *js_malloc(JSContext *ctx, size_t size) { (void)ctx; return malloc(size); }
void *js_realloc(JSContext *ctx, void *ptr, size_t size) { (void)ctx; return realloc(ptr, size); }
void js_free(JSContext *ctx, void *ptr) { (void)ctx; free(ptr); }
static void js_free_prop_enum(JSContext *ctx, JSPropertyEnum *tab, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
        JS_FreeAtom(ctx, tab[i].atom);
    js_free(ctx, tab);
}

static int JS_ToArrayLengthFree(JSContext *ctx, uint32_t *plen, JSValue val, bool is_array_ctor)
{
    (void)is_array_ctor;
    if (JSValue_isInt32(val) && JSValue_asInt32(val) >= 0) {
        *plen = (uint32_t)JSValue_asInt32(val);
        return 0;
    }
    test_set_error(ctx, "Invalid array length");
    return -1;
}

JSValue JS_GetProperty(JSContext *ctx, JSValueConst this_obj, JSAtom prop);
static int JS_SetPropertyInternal(JSContext *ctx, JSValueConst obj, JSAtom prop, JSValue val, int flags);
static bool JS_IsCFunction(JSContext *ctx, JSValueConst val, JSCFunction *func, int magic);
static int JS_OrdinaryIsInstanceOf(JSContext *ctx, JSValueConst val, JSValueConst obj);
static JSValue js_function_hasInstance(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);

static JSValue JS_CallFree(JSContext *ctx, JSValue func_obj, JSValueConst this_obj, int argc, JSValueConst *argv)
{
    test_custom_call_count++;
    test_custom_call_func = func_obj;
    test_custom_call_this = (JSValue)this_obj;
    test_custom_call_argc = argc;
    test_custom_call_arg0 = argc > 0 ? (JSValue)argv[0] : ValueUndefined;
    if (JS_IsCFunction(ctx, func_obj, js_function_hasInstance, 0))
        return JS_OrdinaryIsInstanceOf(ctx, argc > 0 ? argv[0] : ValueUndefined, this_obj) > 0 ? ValueTrue : ValueFalse;
    return test_custom_call_return;
}
static int JS_ToBoolFree(JSContext *ctx, JSValue val)
{
    (void)ctx;
    if (js_is_exception(val))
        return -1;
    return val == ValueTrue ? 1 : 0;
}

static JSValue js_function_hasInstance(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)ctx, (void)this_val, (void)argc, (void)argv;
    return ValueTrue;
}

static JSValue JS_GetPrototypePrimitive(JSContext *ctx, JSValueConst obj)
{
    (void)ctx;
    if (JSValue_isNumber(obj))
        return test_proto_number;
    if (js_is_string(obj))
        return test_proto_string;
    if (JSValue_isBoolean(obj))
        return test_proto_bool;
    return ValueNull;
}

JSObject *JSGlobalObject_prototypeForPrimitive(JSGlobalObject *ctx, uint8_t type)
{
    (void)ctx;
    if (type == NumberObjectType && js_is_object(test_proto_number))
        return (JSObject *)JSValue_asCell(test_proto_number);
    if (type == StringType && js_is_object(test_proto_string))
        return (JSObject *)JSValue_asCell(test_proto_string);
    if (type == BooleanObjectType && js_is_object(test_proto_bool))
        return (JSObject *)JSValue_asCell(test_proto_bool);
    return NULL;
}

JSAtom js_class_name(const VM *rt, int class_id)
{
    (void)rt;
    if (class_id == JS_CLASS_WEAKMAP)
        return test_intern_atom("WeakMap", JS_ATOM_KIND_STRING);
    if (class_id == JS_CLASS_MAP)
        return test_intern_atom("Map", JS_ATOM_KIND_STRING);
    return test_intern_atom("Class", JS_ATOM_KIND_STRING);
}

JSValue JS_NewObjectProtoClass(JSContext *ctx, JSValueConst proto_val, JSClassID class_id)
{
    (void)class_id;
    JSObject *o = test_alloc_cell(sizeof(JSObject) + 8 * sizeof(JSValue));
    Structure *s = Structure_create(ctx->rt, ctx, (JSValue)proto_val, JSFinalObject_typeInfo, &JSFinalObject_info, 0, 8);
    JSCell_initialize(&o->cell, s);
    return JSValue_fromCell(o);
}
static JSValue JS_NewObjectFromShape(JSContext *ctx, JSShape *sh, JSClassID class_id, JSProperty *values)
{
    (void)ctx, (void)class_id;
    Structure *s = (Structure *)(void *)sh;
    JSObject *o = test_alloc_cell(sizeof(JSObject) + 8 * sizeof(JSValue));
    JSCell_initialize(&o->cell, s);
    JSValue *slots = (JSValue *)(o + 1);
    const JSValue *src = (const JSValue *)(const void *)values;
    slots[0] = src[0];
    slots[1] = src[1];
    return JSValue_fromCell(o);
}

typedef struct TestCFunctionData {
    JSFunction fn;
    JSCFunctionData *func;
    int magic;
    JSValue data[2];
} TestCFunctionData;

JSValue JS_NewCFunctionData(JSContext *ctx, JSCFunctionData *func, int length, int magic, int data_len, JSValueConst *data)
{
    (void)length;
    assert(data_len <= 2);
    NativeExecutable *ne = test_alloc_cell(sizeof *ne);
    JSCell_initialize(&ne->cell, test_native_exec_structure);
    ne->target.any = (void *)func;
    ne->magic = magic;
    TestCFunctionData *cf = test_alloc_cell(sizeof *cf);
    JSCell_initialize(&cf->fn.object.cell, test_cfunc_data_structure);
    cf->fn.executableOrRareData = (uintptr_t)&ne->cell;
    cf->fn.scopeChain = (JSScope *)(void *)ctx;
    cf->func = func;
    cf->magic = magic;
    for (int i = 0; i < data_len; i++)
        cf->data[i] = data[i];
    return JSValue_fromCell(cf);
}
static JSValue test_call_cfunc_data(JSContext *ctx, JSValue fn_val, JSValue this_val, int argc, JSValueConst *argv)
{
    TestCFunctionData *cf = (TestCFunctionData *)(void *)JSValue_asCell(fn_val);
    return cf->func(ctx, this_val, argc, argv, cf->magic, cf->data);
}

static JSValue JS_NewCFunction4(JSContext *ctx, JSCFunction *func, JSAtom name, int length, JSCFunctionEnum cproto, int magic, JSValueConst proto_val, int n_fields)
{
    (void)length, (void)proto_val, (void)n_fields;
    NativeExecutable *ne = test_alloc_cell(sizeof *ne);
    JSCell_initialize(&ne->cell, test_native_exec_structure);
    ne->target.any = (void *)func;
    ne->magic = magic;
    ne->name = name;
    JSFunction *fn = test_alloc_cell(sizeof *fn);
    JSCell_initialize(&fn->object.cell, test_js_function_structure);
    fn->executableOrRareData = (uintptr_t)&ne->cell;
    fn->scopeChain = (JSScope *)(void *)ctx;
    if (cproto == JS_CFUNC_constructor || cproto == JS_CFUNC_constructor_magic || cproto == JS_CFUNC_constructor_or_func || cproto == JS_CFUNC_constructor_or_func_magic)
        js_set_flag(&fn->object, JSObjectFlag_constructor, true);
    return JSValue_fromCell(fn);
}
static int js_method_set_properties(JSContext *ctx, JSValue func_obj, JSAtom name, int flags, JSValue home_obj)
{
    (void)ctx, (void)func_obj, (void)name, (void)flags, (void)home_obj;
    return 0;
}
JSValue js_library_function(JSContext *ctx, JSAtom name, const JSCFunctionListEntry *e)
{
    (void)ctx, (void)name;
    if (e->magic == 77)
        return JSValue_fromInt32(770);
    return ValueEmpty;
}
static JSValue JS_InstantiateFunctionListItem2(JSContext *ctx, JSObject *o, JSAtom name, void *entry)
{
    (void)o;
    const JSCFunctionListEntry *e = entry;
    if (e->def_type == JS_DEF_PROP_STRING)
        return JSValue_fromCell(test_make_string(e->u.str));
    if (e->def_type == JS_DEF_CFUNC)
        return JS_NewCFunction4(ctx, e->u.func.cfunc.generic, name, e->u.func.length, e->u.func.cproto, e->magic, ctx->function_proto, 0);
    if (e->def_type == JS_DEF_OBJECT)
        return JS_NewObjectProtoClass(ctx, ValueNull, JS_CLASS_OBJECT);
    return ValueUndefined;
}
static JSValue js_bytecode_autoinit(JSContext *ctx, JSObject *o, JSAtom name, void *opaque)
{
    (void)o, (void)name;
    test_late_bytecode_calls++;
    test_last_bytecode_ctx = ctx;
    test_bytecode_saw_helper_proto = test_helper_proto_ready;
    return JSValue_fromInt32((int32_t)(uintptr_t)opaque + 1000);
}

static bool test_object_flags[TEST_MAX_CELLS][8];
static uint32_t test_cell_index(const void *p)
{
    uintptr_t base = (uintptr_t)test_blocks;
    uintptr_t off = (uintptr_t)p - base;
    assert(off < TEST_NUM_BLOCKS * sizeof(TestBlock));
    uint32_t blk = (uint32_t)(off / blockSize);
    uintptr_t in_blk = (uintptr_t)p - (uintptr_t)&test_blocks[blk].slots[0];
    return blk * TEST_SLOTS_PER_BLOCK + (uint32_t)(in_blk / sizeof(TestCellSlot));
}
bool js_has_flag(const JSObject *o, JSObjectFlag flag) { return test_object_flags[test_cell_index(o)][flag]; }
void js_set_flag(JSObject *o, JSObjectFlag flag, bool value) { test_object_flags[test_cell_index(o)][flag] = value; }

CallData getCallData(JSValue value)
{
    if (js_is_object(value) && JSValue_asCell(value)->type == JSFunctionType)
        return (CallData){ .type = CallData_Native };
    return (CallData){ .type = CallData_None };
}

void core_door(const char *what)
{
    (void)what;
    abort();
}

void Heap_protectCell(VM *vm, JSCell *cell) { (void)vm, (void)cell; }
void Heap_writeBarrierSlowPath(VM *vm, const JSCell *owner) { (void)vm, (void)owner; }
void Heap_reportExtraMemoryAllocated(VM *vm, const JSCell *owner, size_t bytes) { (void)vm, (void)owner, (void)bytes; }
HeapBarrierState *Heap_barrierState(VM *vm) { return &vm->barrierState; }
VM *HeapCell_vm(const void *cell) { return MarkedBlock_blockFor(cell)->vm; }
void *Heap_allocate(VM *vm, size_t size, CellAttributes attributes, AllocationFailureMode mode)
{
    (void)vm, (void)mode;
    if (attributes.cellKind == HeapCell_Auxiliary)
        return test_track(calloc(1, size));
    return test_alloc_cell(size);
}
void *Heap_allocateStructure(VM *vm, size_t size) { (void)vm; return test_alloc_cell(size); }
void *VM_allocatePropertyTable(VM *vm) { (void)vm; return test_alloc_cell(sizeof(PropertyTable)); }
void *VM_allocateStructureRareData(VM *vm) { (void)vm; return test_alloc_cell(sizeof(StructureRareData)); }
void Heap_incrementDeferralDepth(VM *vm) { (void)vm; }
void Heap_decrementDeferralDepthAndGCIfNeeded(VM *vm) { (void)vm; }
bool Heap_isMarked(const void *cell) { (void)cell; return true; }
void Heap_registerWeakGCHashTable(VM *vm, WeakGCHashTable *table) { (void)vm, (void)table; }
void Heap_unregisterWeakGCHashTable(VM *vm, WeakGCHashTable *table) { (void)vm, (void)table; }
void gcSafeMemcpy(JSValue *dst, const JSValue *src, size_t bytes) { memcpy(dst, src, bytes); }
void gcSafeZeroMemory(JSValue *dst, size_t bytes) { memset(dst, 0, bytes); }
JSCell *JSFunction_executable(const JSFunction *f) { return (JSCell *)f->executableOrRareData; }
bool JSAtom_isCanonicalNumericIndexString(VM *vm, JSAtom name) { (void)vm; return JS_AtomIsNumericIndex(NULL, name) > 0; }
bool JSAtom_isPrivateName(VM *vm, JSAtom name) { (void)vm; return JS_AtomGetKind(NULL, name) == JS_ATOM_KIND_PRIVATE; }
bool JSAtom_isSymbol(VM *vm, JSAtom name) { (void)vm; return JS_AtomGetKind(NULL, name) == JS_ATOM_KIND_SYMBOL; }
const CommonIdentifiers *VM_propertyNames(VM *vm)
{
    (void)vm;
    static const CommonIdentifiers names = {
        .underscoreProto = JS_ATOM___proto__,
        .then = JS_ATOM_then,
        .toString = JS_ATOM_toString,
        .valueOf = JS_ATOM_valueOf,
        .toStringTagSymbol = JS_ATOM_Symbol_toStringTag,
        .toPrimitiveSymbol = JS_ATOM_Symbol_toPrimitive,
        .toJSON = JS_ATOM_toJSON,
        .polyProtoPrivateName = JS_ATOM_Private_brand,
    };
    return &names;
}
Structure *JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(JSGlobalObject *ctx, uint8_t indexingType)
{
    Structure *s = ctx->arrays.arrayStructureForIndexingShapeDuringAllocation[(indexingType & IndexingModeMask) >> 1];
    return s ? s : test_array_structure;
}
Structure *JSGlobalObject_originalArrayStructureForIndexingType(JSGlobalObject *ctx, uint8_t indexingType)
{
    (void)ctx, (void)indexingType;
    return test_array_structure;
}
bool JSGlobalObject_isOriginalArrayStructure(JSGlobalObject *ctx, const Structure *s)
{
    (void)ctx;
    return s == test_array_structure;
}
_Noreturn void crashBecauseMemoryIsExhausted(const char *what) { fprintf(stderr, "%s\n", what); abort(); }

VMStructures *VM_structures(VM *vm) { return &vm->structures; }
VMFields *VM_fields(VM *vm) { return &vm->fields; }
RealmWatch *JSGlobalObject_watch(JSGlobalObject *ctx) { return &ctx->watch; }
RealmArrays *JSGlobalObject_arrays(JSGlobalObject *ctx) { return &ctx->arrays; }
Lock *VM_propertyTableMetadataLock(VM *vm, const PropertyTable *table) { (void)vm, (void)table; static Lock lock; return &lock; }
void WatchpointSet_init(WatchpointSet *s, WatchpointState state) { memset(s, 0, sizeof *s); atomic_init(&s->state, state); }
void WatchpointSet_fireAll(VM *vm, WatchpointSet *s, const FireDetail *detail) { (void)vm, (void)detail; if (s) atomic_store_explicit(&s->state, IsInvalidated, memory_order_relaxed); }
void WatchpointSet_deref(WatchpointSet *s) { (void)s; }
WatchpointState InlineWatchpointSet_state(const InlineWatchpointSet *s)
{
    uintptr_t data = atomic_load_explicit(&s->data, memory_order_relaxed);
    return data & 1 ? (WatchpointState)(data >> 1) : WatchpointSet_state((const WatchpointSet *)data);
}
void InlineWatchpointSet_fireAll(VM *vm, InlineWatchpointSet *s, const FireDetail *detail)
{
    (void)vm, (void)detail;
    atomic_store_explicit(&s->data, InlineWatchpointSet_encodeState(IsInvalidated), memory_order_relaxed);
}
void DeferredWatchpointFire_takeWatchpointsToFire(DeferredWatchpointFire *d, WatchpointSet *from)
{
    (void)d;
    if (from)
        atomic_store_explicit(&from->state, IsInvalidated, memory_order_relaxed);
}
void DeferredWatchpointFire_fire(VM *vm, DeferredWatchpointFire *d, const FireDetail *detail) { (void)vm, (void)d, (void)detail; }
bool JSObject_isDefinedByHost(const JSObject *o) { (void)o; return false; }
void JSObject_didChangePrototype(VM *vm, JSObject *o) { (void)vm, (void)o; }
void JSObject_prepareElementsFor(JSGlobalObject *ctx, JSObject *o, TransitionKind kind) { (void)ctx, (void)o, (void)kind; }
void JSGlobalObject_haveABadTime(VM *vm, JSGlobalObject *ctx) { (void)vm, (void)ctx; }
void JSObject_switchToSlowPutArrayStorage(VM *vm, JSObject *o) { (void)vm, (void)o; }

JSObject *JSArray_tryCreateWithValues(JSGlobalObject *ctx, Structure *structure, const JSValue *values, ptrdiff_t stride, uint32_t length)
{
    (void)ctx;
    if (test_fail_array_create)
        return NULL;
    JSObject *a = test_alloc_cell(sizeof(JSObject));
    JSCell_initialize(&a->cell, structure);
    size_t bytes = sizeof(IndexingHeader) + (size_t)(length ? length : 1) * sizeof(JSValue);
    char *raw = test_track(calloc(1, bytes));
    IndexingHeader *h = (IndexingHeader *)(void *)raw;
    h->publicLength = length;
    h->vectorLength = length;
    a->butterfly = (Butterfly *)(void *)(h + 1);
    JSValue *dst = (JSValue *)(void *)a->butterfly;
    for (uint32_t i = 0; i < length; i++)
        dst[i] = values[i * stride];
    return a;
}

typedef struct TestSparseElem {
    uint32_t index;
    JSValue value;
    uint32_t attributes;
    bool present;
} TestSparseElem;

typedef struct TestObjectIndexed {
    JSObject *owner;
    TestSparseElem elems[16];
    uint32_t count;
} TestObjectIndexed;

static TestObjectIndexed test_indexed[32];
static uint32_t test_indexed_count = 0;

static TestObjectIndexed *test_indexed_for(JSObject *o, bool create)
{
    for (uint32_t i = 0; i < test_indexed_count; i++)
        if (test_indexed[i].owner == o)
            return &test_indexed[i];
    if (!create)
        return NULL;
    assert(test_indexed_count < 32);
    test_indexed[test_indexed_count].owner = o;
    test_indexed[test_indexed_count].count = 0;
    return &test_indexed[test_indexed_count++];
}

bool JSObject_getOwnPropertySlotByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot)
{
    (void)ctx;
    TestObjectIndexed *bag = test_indexed_for(o, false);
    if (!bag)
        return false;
    for (uint32_t i = 0; i < bag->count; i++) {
        if (bag->elems[i].present && bag->elems[i].index == index) {
            PropertySlot_setSlot(slot, o, bag->elems[i].attributes, bag->elems[i].value, invalidOffset);
            return true;
        }
    }
    return false;
}
PropertyRefusal JSObject_putByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value)
{
    (void)ctx;
    TestObjectIndexed *bag = test_indexed_for(o, true);
    for (uint32_t i = 0; i < bag->count; i++) {
        if (bag->elems[i].present && bag->elems[i].index == index) {
            if (bag->elems[i].attributes & ReadOnly)
                return PropertyRefusal_ReadOnly;
            bag->elems[i].value = value;
            return PropertyRefusal_None;
        }
    }
    if (!Structure_isStructureExtensible(JSCell_structure(&o->cell)))
        return PropertyRefusal_NotExtensible;
    assert(bag->count < 16);
    bag->elems[bag->count++] = (TestSparseElem){ index, value, 0, true };
    return PropertyRefusal_None;
}
PropertyRefusal JSObject_defineOwnIndexedPropertyOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *d)
{
    PropertySlot own, *pown = &own;
    PropertySlot_init(&own);
    own.internalMethodType = InternalMethodType_GetOwnProperty;
    if (!JSObject_getOwnPropertySlotByIndexOrdinary(ctx, o, index, &own))
        pown = NULL;
    PropertyRefusal refusal = PropertyDescriptor_validate(d, pown, Structure_isStructureExtensible(JSCell_structure(&o->cell)));
    if (refusal != PropertyRefusal_None)
        return refusal;
    JSValue value;
    uint32_t attributes;
    PropertyDescriptor_apply(ctx->rt, ctx, d, pown, &value, &attributes);
    TestObjectIndexed *bag = test_indexed_for(o, true);
    for (uint32_t i = 0; i < bag->count; i++) {
        if (bag->elems[i].present && bag->elems[i].index == index) {
            bag->elems[i].value = value;
            bag->elems[i].attributes = attributes;
            return PropertyRefusal_None;
        }
    }
    assert(bag->count < 16);
    bag->elems[bag->count++] = (TestSparseElem){ index, value, attributes, true };
    return PropertyRefusal_None;
}
bool JSObject_deletePropertyByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index)
{
    (void)ctx;
    TestObjectIndexed *bag = test_indexed_for(o, false);
    if (!bag)
        return true;
    for (uint32_t i = 0; i < bag->count; i++) {
        if (bag->elems[i].present && bag->elems[i].index == index) {
            if (bag->elems[i].attributes & DontDelete)
                return false;
            bag->elems[i].present = false;
            return true;
        }
    }
    return true;
}
void JSObject_forEachOwnIndex(JSObject *o, void (*functor)(void *opaque, uint32_t index, uint32_t attributes), void *opaque_)
{
    TestObjectIndexed *bag = test_indexed_for(o, false);
    if (!bag)
        return;
    uint32_t order[16], n = 0;
    for (uint32_t i = 0; i < bag->count; i++)
        if (bag->elems[i].present)
            order[n++] = i;
    for (uint32_t i = 0; i < n; i++)
        for (uint32_t j = i + 1; j < n; j++)
            if (bag->elems[order[j]].index < bag->elems[order[i]].index) {
                uint32_t tmp = order[i];
                order[i] = order[j];
                order[j] = tmp;
            }
    for (uint32_t i = 0; i < n; i++)
        functor(opaque_, bag->elems[order[i]].index, bag->elems[order[i]].attributes);
}

GetterSetter *GetterSetter_create(VM *vm, JSGlobalObject *ctx, JSValue getter, JSValue setter)
{
    (void)vm, (void)ctx;
    GetterSetter *gs = test_alloc_cell(sizeof *gs);
    JSCell_initialize(&gs->cell, test_getter_setter_structure);
    gs->getter = js_is_object(getter) ? (JSObject *)JSValue_asCell(getter) : NULL;
    gs->setter = js_is_object(setter) ? (JSObject *)JSValue_asCell(setter) : NULL;
    return gs;
}
JSValue GetterSetter_callGetter(JSGlobalObject *ctx, GetterSetter *pair, JSValue thisValue)
{
    test_getter_calls++;
    test_last_getter_this = thisValue;
    if (!pair->getter)
        return ValueUndefined;
    if (JSCell_structure(&pair->getter->cell) == test_cfunc_data_structure)
        return test_call_cfunc_data(ctx, JSValue_fromCell(pair->getter), thisValue, 0, NULL);
    const NativeExecutable *ne = (const NativeExecutable *)(const void *)JSFunction_executable((JSFunction *)(void *)pair->getter);
    return ((JSValue (*)(JSContext *, JSValueConst))(void *)ne->target.any)(ctx, thisValue);
}
bool GetterSetter_callSetter(JSGlobalObject *ctx, GetterSetter *pair, JSValue thisValue, JSValue value)
{
    test_setter_calls++;
    test_last_setter_val = value;
    if (!pair->setter)
        return true;
    if (JSCell_structure(&pair->setter->cell) == test_cfunc_data_structure)
        return !js_is_exception(test_call_cfunc_data(ctx, JSValue_fromCell(pair->setter), thisValue, 1, &value));
    const NativeExecutable *ne = (const NativeExecutable *)(const void *)JSFunction_executable((JSFunction *)(void *)pair->setter);
    JSValue res = ((JSValue (*)(JSContext *, JSValueConst, JSValueConst))(void *)ne->target.any)(ctx, thisValue, value);
    return !js_is_exception(res);
}

static HostClass test_host_class = {
    .info = { .className = "TestHost", .classID = JS_CLASS_INIT_COUNT + 5 },
};

const ClassInfo JSFinalObject_info = { .className = "Object", .classID = JS_CLASS_OBJECT };
const TypeInfo JSFinalObject_typeInfo = { FinalObjectType, 0 };
const ClassInfo CustomGetterSetter_info = { .className = "CustomGetterSetter" };
const TypeInfo CustomGetterSetter_typeInfo = { CustomGetterSetterType, StructureIsImmortal };
const ClassInfo JSModuleRecord_info = { .className = "ModuleRecord" };

static bool test_fn_getOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    return JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
}
static PropertyRefusal test_fn_put(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    return JSObject_putOrdinary(ctx, o, name, value, receiver, slot);
}
static PropertyRefusal test_fn_defineOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *d)
{
    return JSObject_defineOwnPropertyOrdinary(ctx, o, name, d);
}
static bool test_fn_deleteProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot)
{
    return JSObject_deletePropertyOrdinary(ctx, o, name, slot);
}
static bool test_fn_getOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    return JSObject_getOwnPropertyNamesOrdinary(ctx, o, names);
}
static bool test_fn_preventExtensions(JSGlobalObject *ctx, JSObject *o)
{
    JSObject_preventExtensionsOrdinary(ctx, o);
    return true;
}
const PropertyMethods JSFunction_propertyMethods = {
    .getOwnPropertySlot = test_fn_getOwnPropertySlot,
    .put = test_fn_put,
    .defineOwnProperty = test_fn_defineOwnProperty,
    .deleteProperty = test_fn_deleteProperty,
    .getOwnPropertyNames = test_fn_getOwnPropertyNames,
    .preventExtensions = test_fn_preventExtensions,
};
const ClassInfo JSBoundFunction_info = { .className = "Function", .classID = JS_CLASS_BOUND_FUNCTION, .methodTable = { .properties = &JSFunction_propertyMethods } };

const ClassInfo *JSObject_classInfoAlsoInSweep(const JSCell *cell) { return JSCell_classInfo(cell); }
HostClass *HostClass_of(const ClassInfo *info)
{
    while (info->staticPropHashTable && info->parentClass)
        info = info->parentClass;
    return info == &test_host_class.info ? &test_host_class : NULL;
}

#include "JSAPIProperties.c"

JSValue JS_GetProperty(JSContext *ctx, JSValueConst this_obj, JSAtom prop)
{
    return JS_GetPropertyInternal(ctx, this_obj, prop, this_obj, false);
}
static int JS_SetPropertyInternal(JSContext *ctx, JSValueConst obj, JSAtom prop, JSValue val, int flags)
{
    return JS_SetPropertyInternal2(ctx, obj, prop, val, obj, flags);
}

static JSObject *make_plain_object(JSContext *ctx, JSValue proto)
{
    JSObject *o = test_alloc_cell(sizeof(JSObject) + 8 * sizeof(JSValue));
    Structure *s = Structure_create(ctx->rt, ctx, proto, JSFinalObject_typeInfo, &JSFinalObject_info, 0, 8);
    JSCell_initialize(&o->cell, s);
    return o;
}

static JSValue sample_getter(JSContext *ctx, JSValueConst this_val)
{
    (void)ctx;
    if (js_is_object(this_val)) {
        JSAtom tag = test_intern_atom("tag", JS_ATOM_KIND_STRING);
        JSValue v = JSObject_getDirect(ctx->rt, js_cell_object(this_val), tag, NULL);
        JS_FreeAtom(ctx, tag);
        if (v != ValueEmpty)
            return v;
    }
    return JSValue_fromInt32(99);
}

static JSValue sample_setter(JSContext *ctx, JSValueConst this_val, JSValueConst val)
{
    if (js_is_object(this_val)) {
        JSAtom box = test_intern_atom("boxed", JS_ATOM_KIND_STRING);
        JSObject_putDirect(ctx->rt, js_cell_object(this_val), box, (JSValue)val, 0, NULL);
        JS_FreeAtom(ctx, box);
    }
    return ValueUndefined;
}

static JSValue sample_throwing_setter(JSContext *ctx, JSValueConst this_val, JSValueConst val)
{
    (void)this_val, (void)val;
    return test_set_error(ctx, "setter exploded");
}

static JSValue sample_cfunc(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)ctx, (void)this_val, (void)argc, (void)argv;
    return JSValue_fromInt32(123);
}

static JSValue sample_cfunc_magic(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    (void)ctx, (void)this_val, (void)argc, (void)argv;
    return JSValue_fromInt32(magic);
}

static int test_custom_accessor_get_calls = 0;
static int test_custom_accessor_set_calls = 0;
static JSValue test_custom_accessor_val = ValueUndefined;

static JSValue sample_custom_accessor_get(JSGlobalObject *ctx, JSValue this_val, JSAtom name)
{
    (void)ctx, (void)this_val, (void)name;
    test_custom_accessor_get_calls++;
    return test_custom_accessor_val;
}

static bool sample_custom_accessor_set(JSGlobalObject *ctx, JSValue this_val, JSValue value, JSAtom name)
{
    (void)ctx, (void)this_val, (void)name;
    test_custom_accessor_set_calls++;
    test_custom_accessor_val = value;
    return true;
}

static JSValue sample_late_fn(JSContext *ctx, JSValueConst obj, JSAtom name)
{
    (void)ctx, (void)obj, (void)name;
    test_late_calls++;
    return JSValue_fromInt32(555);
}

static bool exotic_define_called = false;
static int exotic_define_calls = 0;
static uint8_t exotic_last_define_present = 0;
static PropertyRefusal exotic_next_refusal = PropertyRefusal_None;
static bool exotic_prevent_ext_result = true;
static int exotic_own_prop_calls = 0;
static bool exotic_throw_on_second_own_prop = false;
static JSValue exotic_morph_proto = ValueNull;
static JSAtom exotic_trap_names[4];
static uint32_t exotic_trap_name_count = 0;

static bool exotic_getOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    exotic_own_prop_calls++;
    if (exotic_morph_proto != ValueNull) {
        JSValue next_proto = exotic_morph_proto;
        exotic_morph_proto = ValueNull;
        JSObject_setPrototypeOrdinary(ctx, o, next_proto);
        return false;
    }
    if (exotic_throw_on_second_own_prop && exotic_own_prop_calls == 2) {
        test_set_error(ctx, "trap threw on second key");
        return false;
    }
    return JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
}
static PropertyRefusal exotic_defineOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *d)
{
    exotic_define_called = true;
    exotic_define_calls++;
    exotic_last_define_present = d->present;
    if (exotic_next_refusal != PropertyRefusal_None)
        return exotic_next_refusal;
    return JSObject_defineOwnPropertyOrdinary(ctx, o, name, d);
}
static PropertyRefusal exotic_defineOwnIndexedProperty(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *d)
{
    exotic_define_called = true;
    if (exotic_next_refusal != PropertyRefusal_None)
        return exotic_next_refusal;
    return JSObject_defineOwnIndexedPropertyOrdinary(ctx, o, index, d);
}
static PropertyRefusal exotic_put(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    if (exotic_next_refusal != PropertyRefusal_None)
        return exotic_next_refusal;
    return JSObject_putOrdinary(ctx, o, name, value, receiver, slot);
}
static PropertyRefusal exotic_putByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode)
{
    if (exotic_next_refusal != PropertyRefusal_None)
        return exotic_next_refusal;
    return JSObject_putByIndexWithReceiverOrdinary(ctx, o, index, value, receiver, isStrictMode);
}
static bool exotic_getOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    (void)ctx, (void)o;
    for (uint32_t i = 0; i < exotic_trap_name_count; i++)
        names->name(names->opaque, exotic_trap_names[i], OwnPropertyNames_attributesUnknown);
    return true;
}
static bool exotic_preventExtensions(JSGlobalObject *ctx, JSObject *o)
{
    if (!exotic_prevent_ext_result)
        return false;
    JSObject_preventExtensionsOrdinary(ctx, o);
    return true;
}
static bool exotic_setPrototype(JSGlobalObject *ctx, JSObject *o, JSValue proto)
{
    (void)ctx, (void)o, (void)proto;
    return false;
}
static JSValue exotic_getPrototype(JSGlobalObject *ctx, JSObject *o)
{
    (void)ctx;
    return Structure_storedPrototype(JSCell_structure(&o->cell), o);
}

static const PropertyMethods exotic_methods = {
    .getOwnPropertySlot = exotic_getOwnPropertySlot,
    .put = exotic_put,
    .putByIndex = exotic_putByIndex,
    .defineOwnProperty = exotic_defineOwnProperty,
    .defineOwnIndexedProperty = exotic_defineOwnIndexedProperty,
    .getOwnPropertyNames = exotic_getOwnPropertyNames,
    .getPrototype = exotic_getPrototype,
    .setPrototype = exotic_setPrototype,
    .preventExtensions = exotic_preventExtensions,
};

static const ClassInfo exotic_class_info = {
    .className = "ExoticObj",
    .classID = JS_CLASS_OBJECT,
    .methodTable = { .properties = &exotic_methods },
};
static const ClassInfo typed_array_info = {
    .className = "Uint8Array",
    .classID = JS_CLASS_UINT8_ARRAY,
    .methodTable = { .properties = &exotic_methods },
};
static const ClassInfo proxy_info = {
    .className = "Object",
    .classID = JS_CLASS_PROXY,
    .methodTable = { .properties = &exotic_methods },
};
static const ClassInfo module_ns_info = {
    .className = "Module",
    .classID = JS_CLASS_MODULE_NS,
};
static const ClassInfo array_info = {
    .className = "Array",
    .classID = JS_CLASS_ARRAY,
    .methodTable = { .properties = &exotic_methods },
};
static const ClassInfo global_info = { .className = "Object", .classID = JS_CLASS_OBJECT };
static const ClassInfo error_info = { .className = "Error", .classID = JS_CLASS_ERROR };
static const ClassInfo string_info = { .className = "string" };
static const ClassInfo symbol_info = { .className = "symbol" };
static const ClassInfo gs_info = { .className = "GetterSetter" };
static const ClassInfo native_exec_info = { .className = "NativeExecutable" };
static const ClassInfo func_exec_info = { .className = "FunctionExecutable" };
static const ClassInfo unlinked_exec_info = { .className = "UnlinkedFunctionExecutable" };
static const ClassInfo func_info = { .className = "Function", .classID = JS_CLASS_C_FUNCTION, .methodTable = { .properties = &JSFunction_propertyMethods } };
static const ClassInfo string_obj_info = { .className = "String", .classID = JS_CLASS_STRING };

static void setup_env(void)
{
    test_init_builtin_atoms();
    bool first_half_ok = ((uintptr_t)&test_block_pool[0] & ~(uintptr_t)UINT32_MAX) == ((uintptr_t)&test_block_pool[TEST_NUM_BLOCKS - 1] & ~(uintptr_t)UINT32_MAX);
    test_blocks = first_half_ok ? &test_block_pool[0] : &test_block_pool[TEST_NUM_BLOCKS];
    test_subspace.space = &test_marked_space;
    for (uint32_t i = 0; i < TEST_NUM_BLOCKS; i++) {
        test_blocks[i].header.vm = &test_vm;
        test_blocks[i].header.subspace = &test_subspace;
    }
    structureIDBase = (uintptr_t)&test_blocks[0] & ~(uintptr_t)UINT32_MAX;
    assert(((uintptr_t)&test_blocks[TEST_NUM_BLOCKS - 1] & ~(uintptr_t)UINT32_MAX) == structureIDBase);

    test_realm.rt = &test_vm;
    test_other_realm.rt = &test_vm;

    Structure *meta = test_alloc_cell(sizeof(Structure));
    meta->classInfo = &JSFinalObject_info;
    meta->typeInfoBlob = TypeInfoBlob_make(0, StructureType, 0);
    test_vm.structures.structureStructure = meta;
    test_vm.structures.propertyTableStructure = meta;
    test_vm.structures.structureRareDataStructure = meta;
    test_vm.structures.structureChainStructure = meta;

    test_string_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ StringType, 0 }, &string_info, 0, 0);
    test_symbol_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ SymbolType, 0 }, &symbol_info, 0, 0);
    test_getter_setter_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ GetterSetterType, 0 }, &gs_info, 0, 0);
    test_native_exec_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ NativeExecutableType, 0 }, &native_exec_info, 0, 0);
    test_func_exec_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ FunctionExecutableType, 0 }, &func_exec_info, 0, 0);
    test_unlinked_exec_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ UnlinkedFunctionExecutableType, 0 }, &unlinked_exec_info, 0, 0);
    test_js_function_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ JSFunctionType, OverridesGetOwnPropertySlot | OverridesPut | OverridesGetOwnPropertyNames }, &func_info, 0, 0);
    test_cfunc_data_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ JSFunctionType, OverridesGetOwnPropertySlot | OverridesPut | OverridesGetOwnPropertyNames }, &func_info, 0, 0);
    test_bound_function_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ JSFunctionType, OverridesGetOwnPropertySlot | OverridesPut | OverridesGetOwnPropertyNames }, &JSBoundFunction_info, 0, 0);
    test_error_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ ErrorInstanceType, 0 }, &error_info, 0, 0);
    test_array_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ ArrayType, 0 }, &array_info, IsArray | ContiguousShape, 0);
    test_typed_array_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ Uint8ArrayType, 0 }, &typed_array_info, 0, 0);
    test_module_ns_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ ModuleNamespaceObjectType, 0 }, &module_ns_info, 0, 0);
    test_proxy_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ ProxyObjectType, OverridesGetOwnPropertySlot | OverridesGetPrototype | OverridesPut | OverridesGetOwnPropertyNames }, &proxy_info, 0, 0);
    test_global_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ GlobalObjectType, 0 }, &global_info, 0, 0);
    test_string_obj_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ StringObjectType, 0 }, &string_obj_info, 0, 0);
    test_host_structure = Structure_create(&test_vm, &test_realm, ValueNull, (TypeInfo){ HostObjectType, 0 }, &test_host_class.info, 0, 0);

    test_realm.arrays.arrayStructureForIndexingShapeDuringAllocation[(IsArray | UndecidedShape) >> 1] = test_array_structure;
    test_realm.global_obj = JSValue_fromCell(make_plain_object(&test_realm, ValueNull));
    static JSValue class_protos[JS_CLASS_INIT_COUNT];
    class_protos[JS_CLASS_ARRAY] = JSValue_fromCell(make_plain_object(&test_realm, ValueNull));
    test_realm.class_proto = class_protos;
    test_realm.function_proto = JSValue_fromCell(make_plain_object(&test_realm, ValueNull));
}

static void test_lookup_and_has(JSContext *ctx)
{
    JSAtom a_own = test_intern_atom("own", JS_ATOM_KIND_STRING);
    JSAtom a_proto = test_intern_atom("inherited", JS_ATOM_KIND_STRING);
    JSAtom a_get = test_intern_atom("acc", JS_ATOM_KIND_STRING);
    JSAtom a_tag = test_intern_atom("tag", JS_ATOM_KIND_STRING);
    JSAtom a_missing = test_intern_atom("missing", JS_ATOM_KIND_STRING);
    JSAtom a_big_idx = test_intern_atom("2147483648", JS_ATOM_KIND_STRING);
    JSAtom a_idx0 = __JS_AtomFromUInt32(0);

    JSObject *proto = make_plain_object(ctx, ValueNull);
    JSObject *obj = make_plain_object(ctx, JSValue_fromCell(proto));
    JSObject *recv = make_plain_object(ctx, ValueNull);

    JSObject_putDirect(ctx->rt, proto, a_proto, JSValue_fromInt32(42), 0, NULL);
    JSObject_putDirect(ctx->rt, obj, a_own, JSValue_fromInt32(7), 0, NULL);
    JSObject_putDirect(ctx->rt, recv, a_tag, JSValue_fromInt32(888), 0, NULL);

    JSValue getter = JS_NewCFunction4(ctx, (JSCFunction *)(void *)sample_getter, JS_ATOM_empty_string, 0, JS_CFUNC_getter, 0, ctx->function_proto, 0);
    GetterSetter *gs = GetterSetter_create(ctx->rt, ctx, getter, ValueUndefined);
    JSObject_putDirect(ctx->rt, proto, a_get, JSValue_fromCell(gs), Accessor, NULL);

    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_idx0, JSValue_fromInt32(10), ValueUndefined, ValueUndefined, JS_PROP_C_W_E | JS_PROP_HAS_VALUE) == true);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_big_idx, JSValue_fromInt32(20), ValueUndefined, ValueUndefined, JS_PROP_C_W_E | JS_PROP_HAS_VALUE) == true);

    test_atom_is_array_index_calls = 0;
    test_parse_index_calls = 0;
    assert(JS_GetPropertyInternal(ctx, JSValue_fromCell(obj), a_own, JSValue_fromCell(obj), false) == JSValue_fromInt32(7));
    assert(test_atom_is_array_index_calls == 1 && test_parse_index_calls == 1);
    assert(JS_GetPropertyInternal(ctx, JSValue_fromCell(obj), a_proto, JSValue_fromCell(obj), false) == JSValue_fromInt32(42));
    assert(JS_GetPropertyInternal(ctx, JSValue_fromCell(obj), a_idx0, JSValue_fromCell(obj), false) == JSValue_fromInt32(10));
    assert(JS_GetPropertyInternal(ctx, JSValue_fromCell(obj), a_big_idx, JSValue_fromCell(obj), false) == JSValue_fromInt32(20));

    test_getter_calls = 0;
    assert(JS_GetPropertyInternal(ctx, JSValue_fromCell(obj), a_get, JSValue_fromCell(recv), false) == JSValue_fromInt32(888));
    assert(test_getter_calls == 1 && test_last_getter_this == JSValue_fromCell(recv));

    assert(JS_GetPropertyInternal(ctx, JSValue_fromCell(obj), a_missing, JSValue_fromCell(obj), false) == JS_UNDEFINED);
    assert(!JS_HasException(ctx));
    assert(JS_GetPropertyInternal(ctx, JSValue_fromCell(obj), a_missing, JSValue_fromCell(obj), true) == JS_EXCEPTION);
    assert(JS_HasException(ctx) && strstr(test_last_error, "missing"));
    test_clear_error(ctx);

    assert(JS_GetPropertyInternal(ctx, JS_EXCEPTION, a_own, JS_EXCEPTION, false) == JS_EXCEPTION);

    JSValue str = JSValue_fromCell(test_make_string("hi"));
    assert(JS_GetPropertyInternal(ctx, str, JS_ATOM_length, str, false) == JSValue_fromInt32(2));
    JSValue ch0 = JS_GetPropertyInternal(ctx, str, a_idx0, str, false);
    assert(js_is_string(ch0) && strcmp(JS_ToCStringLen(ctx, NULL, ch0), "h") == 0);

    assert(JS_GetPropertyInternal(ctx, ValueNull, a_own, ValueNull, false) == JS_EXCEPTION);
    assert(JS_HasException(ctx) && test_last_not_an_object_atom == a_own);
    test_clear_error(ctx);

    assert(JS_HasProperty(ctx, JSValue_fromCell(obj), a_own) == true);
    assert(JS_HasProperty(ctx, JSValue_fromCell(obj), a_proto) == true);
    assert(JS_HasProperty(ctx, JSValue_fromCell(obj), a_idx0) == true);
    assert(JS_HasProperty(ctx, JSValue_fromCell(obj), a_big_idx) == true);
    assert(JS_HasProperty(ctx, JSValue_fromCell(obj), a_missing) == false);
    assert(JS_HasProperty(ctx, JSValue_fromInt32(5), a_own) == false);

    JSObject *morph_proto = make_plain_object(ctx, ValueNull);
    JSAtom a_morph = test_intern_atom("morphed", JS_ATOM_KIND_STRING);
    JSObject_putDirect(ctx->rt, morph_proto, a_morph, JSValue_fromInt32(5), 0, NULL);
    JSObject *ex_morph = test_alloc_cell(sizeof(JSObject));
    Structure *ex_ms = Structure_create(ctx->rt, ctx, ValueNull, (TypeInfo){ ObjectType, OverridesGetOwnPropertySlot }, &exotic_class_info, 0, 0);
    JSCell_initialize(&ex_morph->cell, ex_ms);
    exotic_morph_proto = JSValue_fromCell(morph_proto);
    assert(JS_HasProperty(ctx, JSValue_fromCell(ex_morph), a_morph) == true);
    JS_FreeAtom(ctx, a_morph);

    JS_FreeAtom(ctx, a_own);
    JS_FreeAtom(ctx, a_proto);
    JS_FreeAtom(ctx, a_get);
    JS_FreeAtom(ctx, a_tag);
    JS_FreeAtom(ctx, a_missing);
    JS_FreeAtom(ctx, a_big_idx);
}

static void test_define_assign_delete(JSContext *ctx)
{
    JSAtom a_x = test_intern_atom("x", JS_ATOM_KIND_STRING);
    JSAtom a_ro = test_intern_atom("ro", JS_ATOM_KIND_STRING);
    JSAtom a_acc = test_intern_atom("acc2", JS_ATOM_KIND_STRING);
    JSAtom a_big = test_intern_atom("2147483649", JS_ATOM_KIND_STRING);
    JSAtom a_none = test_intern_atom("none", JS_ATOM_KIND_STRING);

    assert(JS_DefineProperty(ctx, JSValue_fromInt32(1), a_x, JSValue_fromInt32(1), ValueUndefined, ValueUndefined, JS_PROP_HAS_VALUE) == -1);
    assert(JS_HasException(ctx));
    test_clear_error(ctx);

    JSObject *obj = make_plain_object(ctx, ValueNull);
    test_atom_is_array_index_calls = 0;
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_x, JSValue_fromInt32(11), ValueUndefined, ValueUndefined, JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE | JS_PROP_HAS_VALUE) == true);
    assert(test_atom_is_array_index_calls == 1);
    int pflags = 0;
    assert(JS_GetOwnPropertyInternal2(ctx, NULL, obj, a_x, &pflags) == true);
    assert((pflags & JS_PROP_CONFIGURABLE) && (pflags & JS_PROP_WRITABLE) && !(pflags & JS_PROP_ENUMERABLE));

    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_x, JSValue_fromInt32(12), ValueUndefined, ValueUndefined, JS_PROP_ENUMERABLE | JS_PROP_HAS_VALUE) == true);
    assert(JS_GetOwnPropertyInternal2(ctx, NULL, obj, a_x, &pflags) == true);
    assert((pflags & JS_PROP_CONFIGURABLE) && (pflags & JS_PROP_WRITABLE) && !(pflags & JS_PROP_ENUMERABLE));
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_x) == JSValue_fromInt32(12));

    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_ro, JSValue_fromInt32(99), ValueUndefined, ValueUndefined, JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_CONFIGURABLE) == true);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_ro, JSValue_fromInt32(100), ValueUndefined, ValueUndefined, JS_PROP_HAS_VALUE | JS_PROP_THROW) == -1);
    assert(strstr(test_last_error, "readonly"));
    test_clear_error(ctx);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_ro, ValueUndefined, ValueUndefined, ValueUndefined, JS_PROP_HAS_CONFIGURABLE | JS_PROP_CONFIGURABLE | JS_PROP_THROW) == -1);
    assert(strstr(test_last_error, "configurable"));
    test_clear_error(ctx);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_ro, ValueUndefined, ValueUndefined, ValueUndefined, JS_PROP_HAS_ENUMERABLE | JS_PROP_ENUMERABLE | JS_PROP_THROW) == -1);
    assert(strstr(test_last_error, "enumerable"));
    test_clear_error(ctx);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_ro, ValueUndefined, ValueUndefined, ValueUndefined, JS_PROP_HAS_WRITABLE | JS_PROP_WRITABLE | JS_PROP_THROW) == -1);
    assert(strstr(test_last_error, "writable"));
    test_clear_error(ctx);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_ro, ValueUndefined, ValueUndefined, ValueUndefined, JS_PROP_HAS_GET | JS_PROP_THROW) == -1);
    assert(strstr(test_last_error, "access mechanism"));
    test_clear_error(ctx);

    JSValue gfn = JS_NewCFunction4(ctx, (JSCFunction *)(void *)sample_getter, JS_ATOM_empty_string, 0, JS_CFUNC_getter, 0, ctx->function_proto, 0);
    JSValue sfn = JS_NewCFunction4(ctx, (JSCFunction *)(void *)sample_setter, JS_ATOM_empty_string, 1, JS_CFUNC_setter, 0, ctx->function_proto, 0);
    JSValue gfn2 = JS_NewCFunction4(ctx, (JSCFunction *)(void *)sample_getter, JS_ATOM_empty_string, 0, JS_CFUNC_getter, 1, ctx->function_proto, 0);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_acc, ValueUndefined, gfn, sfn, JS_PROP_HAS_GET | JS_PROP_HAS_SET | JS_PROP_HAS_CONFIGURABLE) == true);
    JSPropertyDescriptor desc;
    assert(JS_GetOwnPropertyInternal2(ctx, &desc, obj, a_acc, &pflags) == true);
    assert((pflags & JS_PROP_GETSET) && desc.getter == gfn && desc.setter == sfn);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_acc, ValueUndefined, gfn2, ValueUndefined, JS_PROP_HAS_GET | JS_PROP_THROW) == -1);
    assert(strstr(test_last_error, "getter"));
    test_clear_error(ctx);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_acc, ValueUndefined, ValueUndefined, gfn2, JS_PROP_HAS_SET | JS_PROP_THROW) == -1);
    assert(strstr(test_last_error, "setter"));
    test_clear_error(ctx);

    JSAtom a_cacc = test_intern_atom("cacc", JS_ATOM_KIND_STRING);
    CustomGetterSetter *cgs = test_alloc_cell(sizeof *cgs);
    if (!ctx->rt->structures.customGetterSetterStructure)
        ctx->rt->structures.customGetterSetterStructure = Structure_create(ctx->rt, NULL, ValueNull, CustomGetterSetter_typeInfo, &CustomGetterSetter_info, 0, 0);
    JSCell_initialize(&cgs->cell, ctx->rt->structures.customGetterSetterStructure);
    cgs->getter = sample_custom_accessor_get;
    cgs->setter = sample_custom_accessor_set;
    JSObject_putDirect(ctx->rt, obj, a_cacc, JSValue_fromCell(cgs), CustomAccessor | DontDelete, NULL);
    test_custom_accessor_get_calls = 0;
    test_custom_accessor_set_calls = 0;
    test_custom_accessor_val = JSValue_fromInt32(321);
    JSPropertyDescriptor cdesc, cdesc2;
    assert(JS_GetOwnPropertyInternal2(ctx, &cdesc, obj, a_cacc, &pflags) == true);
    assert(test_custom_accessor_get_calls == 0);
    assert((pflags & JS_PROP_GETSET) && JS_IsFunction(ctx, cdesc.getter) && JS_IsFunction(ctx, cdesc.setter));
    assert(JS_GetOwnPropertyInternal2(ctx, &cdesc2, obj, a_cacc, &pflags) == true);
    assert(test_custom_accessor_get_calls == 0 && cdesc2.getter == cdesc.getter && cdesc2.setter == cdesc.setter);
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_cacc) == JSValue_fromInt32(321));
    assert(test_custom_accessor_get_calls == 1);
    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(obj), a_cacc, JSValue_fromInt32(654), JSValue_fromCell(obj), JS_PROP_THROW) == true);
    assert(test_custom_accessor_set_calls == 1 && test_custom_accessor_val == JSValue_fromInt32(654));
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_cacc, ValueUndefined, cdesc.getter, cdesc.setter, JS_PROP_HAS_GET | JS_PROP_HAS_SET | JS_PROP_THROW) == true);
    JS_FreeAtom(ctx, a_cacc);

    test_atom_is_array_index_calls = 0;
    test_parse_index_calls = 0;
    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(obj), a_x, JSValue_fromInt32(25), JSValue_fromCell(obj), JS_PROP_THROW) == true);
    assert(test_atom_is_array_index_calls == 1 && test_parse_index_calls == 1);
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_x) == JSValue_fromInt32(25));

    test_setter_calls = 0;
    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(obj), a_acc, JSValue_fromInt32(77), JSValue_fromCell(obj), JS_PROP_THROW) == true);
    assert(test_setter_calls == 1 && test_last_setter_val == JSValue_fromInt32(77));

    JSAtom a_tset = test_intern_atom("tset", JS_ATOM_KIND_STRING);
    JSValue tsfn = JS_NewCFunction4(ctx, (JSCFunction *)(void *)sample_throwing_setter, JS_ATOM_empty_string, 1, JS_CFUNC_setter, 0, ctx->function_proto, 0);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_tset, ValueUndefined, ValueUndefined, tsfn, JS_PROP_HAS_SET | JS_PROP_CONFIGURABLE) == true);
    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(obj), a_tset, JSValue_fromInt32(1), JSValue_fromCell(obj), 0) == -1);
    assert(JS_HasException(ctx) && strstr(test_last_error, "setter exploded"));
    test_clear_error(ctx);
    JS_FreeAtom(ctx, a_tset);

    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(obj), a_ro, JSValue_fromInt32(1), JSValue_fromCell(obj), 0) == false);
    assert(!JS_HasException(ctx));
    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(obj), a_ro, JSValue_fromInt32(1), JSValue_fromCell(obj), JS_PROP_THROW) == -1);
    assert(JS_HasException(ctx));
    test_clear_error(ctx);

    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(obj), a_none, JSValue_fromInt32(1), JSValue_fromCell(obj), JS_PROP_NO_ADD) == -1);
    assert(JS_HasException(ctx) && strstr(test_last_error, "none"));
    test_clear_error(ctx);
    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(obj), a_x, JSValue_fromInt32(26), JSValue_fromCell(obj), JS_PROP_NO_ADD | JS_PROP_THROW) == true);
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_x) == JSValue_fromInt32(26));

    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(obj), a_big, JSValue_fromInt32(314), JSValue_fromCell(obj), JS_PROP_THROW) == true);
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_big) == JSValue_fromInt32(314));

    JSObject *key_obj = make_plain_object(ctx, ValueNull);
    test_value_to_atom_calls = 0;
    assert(JS_SetPropertyValue(ctx, ValueNull, JSValue_fromCell(key_obj), JSValue_fromInt32(1), JS_PROP_THROW) == -1);
    assert(test_value_to_atom_calls == 0 && test_last_not_an_object_atom == JS_ATOM_NULL);
    test_clear_error(ctx);

    JSValue key_str = JSValue_fromCell(test_make_string("foo"));
    assert(JS_SetPropertyValue(ctx, ValueNull, key_str, JSValue_fromInt32(1), JS_PROP_THROW) == -1);
    assert(test_value_to_atom_calls == 1 && strstr(test_last_error, "foo"));
    test_clear_error(ctx);

    assert(JS_SetPropertyValue(ctx, JSValue_fromCell(obj), key_str, JSValue_fromInt32(88), JS_PROP_THROW) == true);
    JSAtom a_foo = test_intern_atom("foo", JS_ATOM_KIND_STRING);
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_foo) == JSValue_fromInt32(88));

    DeletePropertySlot dslot;
    assert(JSObject_deleteProperty(ctx, obj, a_x, &dslot) == true && dslot.type == DeletePropertySlot_DeleteHit);
    assert(JS_HasProperty(ctx, JSValue_fromCell(obj), a_x) == false);
    assert(JS_GetOwnPropertyInternal2(ctx, NULL, obj, a_x, NULL) == false);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_x, JSValue_fromInt32(999), ValueUndefined, ValueUndefined, JS_PROP_C_W_E | JS_PROP_HAS_VALUE) == true);
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_x) == JSValue_fromInt32(999));

    assert(JSObject_deleteProperty(ctx, obj, a_ro, &dslot) == false && dslot.type == DeletePropertySlot_Nonconfigurable);
    assert(JS_HasProperty(ctx, JSValue_fromCell(obj), a_ro) == true);

    assert(JSObject_deletePropertyByIndex(ctx, obj, 2147483649u) == true);
    assert(JS_HasProperty(ctx, JSValue_fromCell(obj), a_big) == false);

    JSObject *ex = test_alloc_cell(sizeof(JSObject) + 4 * sizeof(JSValue));
    Structure *exs = Structure_create(ctx->rt, ctx, ValueNull, (TypeInfo){ ObjectType, OverridesPut | OverridesGetOwnPropertySlot }, &exotic_class_info, 0, 4);
    JSCell_initialize(&ex->cell, exs);
    exotic_define_called = false;
    exotic_own_prop_calls = 0;
    exotic_next_refusal = PropertyRefusal_TrapReturnedFalse;
    assert(JS_DefineProperty(ctx, JSValue_fromCell(ex), a_x, JSValue_fromInt32(1), ValueUndefined, ValueUndefined, JS_PROP_NO_EXOTIC | JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE | JS_PROP_HAS_VALUE) == true);
    assert(!exotic_define_called && exotic_own_prop_calls == 0);
    int ex_flags = 0;
    assert(JS_GetOwnPropertyInternal2(ctx, NULL, ex, a_x, &ex_flags) == true && (ex_flags & (JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE)) == (JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE));
    assert(JS_DefineProperty(ctx, JSValue_fromCell(ex), a_x, JSValue_fromInt32(2), ValueUndefined, ValueUndefined, JS_PROP_HAS_VALUE | JS_PROP_THROW) == -1);
    assert(exotic_define_called && strstr(test_last_error, "defineProperty"));
    test_clear_error(ctx);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(ex), a_x, JSValue_fromInt32(2), ValueUndefined, ValueUndefined, JS_PROP_HAS_VALUE) == false);
    assert(!JS_HasException(ctx));
    exotic_next_refusal = PropertyRefusal_Ignored;
    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(ex), a_x, JSValue_fromInt32(3), JSValue_fromCell(ex), JS_PROP_THROW) == false);
    assert(!JS_HasException(ctx));
    exotic_next_refusal = PropertyRefusal_TrapReturnedFalse;
    test_strict_mode = true;
    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(ex), a_x, JSValue_fromInt32(3), JSValue_fromCell(ex), JS_PROP_THROW_STRICT) == -1);
    assert(strstr(test_last_error, "'set' trap"));
    test_clear_error(ctx);
    test_strict_mode = false;
    exotic_next_refusal = PropertyRefusal_None;

    JSArrayBufferView *ta = test_alloc_cell(sizeof *ta);
    JSCell_initialize(&ta->object.cell, test_typed_array_structure);
    ta->mode = 0;
    JSAtom a_neg = test_intern_numeric("-1");
    JSAtom a_0 = __JS_AtomFromUInt32(0);
    exotic_next_refusal = PropertyRefusal_NotExtensible;
    assert(JS_DefineProperty(ctx, JSValue_fromCell(ta), a_neg, JSValue_fromInt32(1), ValueUndefined, ValueUndefined, JS_PROP_HAS_VALUE | JS_PROP_THROW) == -1);
    assert(strstr(test_last_error, "canonical numeric"));
    test_clear_error(ctx);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(ta), a_0, JSValue_fromInt32(1), ValueUndefined, ValueUndefined, JS_PROP_HAS_VALUE | JS_PROP_THROW) == -1);
    assert(strstr(test_last_error, "out-of-bounds"));
    test_clear_error(ctx);
    exotic_next_refusal = PropertyRefusal_ChangeAccessMechanism;
    assert(JS_DefineProperty(ctx, JSValue_fromCell(ta), a_0, JSValue_fromInt32(1), ValueUndefined, ValueUndefined, JS_PROP_HAS_VALUE | JS_PROP_THROW) == -1);
    assert(strstr(test_last_error, "accessor"));
    test_clear_error(ctx);
    ta->mode = isHavingArrayBufferMode;
    ta->vector = NULL;
    assert(JS_DefineProperty(ctx, JSValue_fromCell(ta), a_0, JSValue_fromInt32(1), ValueUndefined, ValueUndefined, JS_PROP_HAS_VALUE | JS_PROP_THROW) == -1);
    assert(strstr(test_last_error, "detached"));
    test_clear_error(ctx);
    test_atom_is_numeric_err = 1;
    assert(JS_DefineProperty(ctx, JSValue_fromCell(ta), a_0, JSValue_fromInt32(1), ValueUndefined, ValueUndefined, JS_PROP_HAS_VALUE) == -1);
    assert(JS_HasException(ctx));
    test_clear_error(ctx);
    test_atom_is_numeric_err = 0;
    exotic_next_refusal = PropertyRefusal_None;

    JSObject *arr = test_alloc_cell(sizeof(JSObject));
    JSCell_initialize(&arr->cell, test_array_structure);
    assert(js_refuse(ctx, PropertyRefusal_ReadOnly, JSValue_fromCell(arr), JS_ATOM_length, JS_PROP_THROW, true) == -1);
    assert(strstr(test_last_error, "Array length is not writable"));
    test_clear_error(ctx);
    assert(js_refuse(ctx, PropertyRefusal_NotConfigurable, JSValue_fromCell(arr), JS_ATOM_length, JS_PROP_THROW, true) == -1);
    assert(strstr(test_last_error, "Unable to delete property."));
    test_clear_error(ctx);
    assert(js_refuse(ctx, PropertyRefusal_NotExtensible, JSValue_fromCell(arr), a_0, JS_PROP_THROW, false) == -1);
    assert(strstr(test_last_error, "readonly"));
    test_clear_error(ctx);
    assert(js_refuse(ctx, PropertyRefusal_NotExtensible, JSValue_fromCell(arr), a_0, JS_PROP_THROW, true) == -1);
    assert(strstr(test_last_error, "not extensible"));
    test_clear_error(ctx);

    JS_FreeAtom(ctx, a_x);
    JS_FreeAtom(ctx, a_ro);
    JS_FreeAtom(ctx, a_acc);
    JS_FreeAtom(ctx, a_big);
    JS_FreeAtom(ctx, a_none);
    JS_FreeAtom(ctx, a_foo);
    JS_FreeAtom(ctx, a_neg);
}

static void test_enumeration(JSContext *ctx)
{
    JSAtom a_str1 = test_intern_atom("alpha", JS_ATOM_KIND_STRING);
    JSAtom a_str2 = test_intern_atom("hidden", JS_ATOM_KIND_STRING);
    JSAtom a_sym1 = test_intern_atom("Symbol.testOne", JS_ATOM_KIND_SYMBOL);
    JSAtom a_sym2 = test_intern_atom("Symbol.testTwo", JS_ATOM_KIND_SYMBOL);
    JSAtom a_idx5 = __JS_AtomFromUInt32(5);
    JSAtom a_idx2 = __JS_AtomFromUInt32(2);

    JSObject *obj = make_plain_object(ctx, ValueNull);
    JSObject_putDirect(ctx->rt, obj, a_sym1, JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(ctx->rt, obj, a_str1, JSValue_fromInt32(2), 0, NULL);
    JSObject_putDirect(ctx->rt, obj, a_str2, JSValue_fromInt32(3), DontEnum, NULL);
    JSObject_putDirect(ctx->rt, obj, a_sym2, JSValue_fromInt32(4), DontEnum, NULL);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_idx5, JSValue_fromInt32(5), ValueUndefined, ValueUndefined, JS_PROP_C_W_E | JS_PROP_HAS_VALUE) == true);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(obj), a_idx2, JSValue_fromInt32(2), ValueUndefined, ValueUndefined, JS_PROP_C_W_E | JS_PROP_HAS_VALUE) == true);

    JSPropertyEnum *tab = NULL;
    uint32_t len = 0;
    assert(JS_GetOwnPropertyNamesInternal(ctx, &tab, &len, obj, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | JS_GPN_SET_ENUM) == 0);
    assert(len == 6);
    assert(tab[0].atom == a_idx2 && tab[0].is_enumerable);
    assert(tab[1].atom == a_idx5 && tab[1].is_enumerable);
    assert(tab[2].atom == a_str1 && tab[2].is_enumerable);
    assert(tab[3].atom == a_str2 && !tab[3].is_enumerable);
    assert(tab[4].atom == a_sym1 && tab[4].is_enumerable);
    assert(tab[5].atom == a_sym2 && !tab[5].is_enumerable);
    js_free_prop_enum(ctx, tab, len);

    assert(JS_GetOwnPropertyNamesInternal(ctx, &tab, &len, obj, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0);
    assert(len == 3 && tab[0].atom == a_idx2 && tab[1].atom == a_idx5 && tab[2].atom == a_str1);
    js_free_prop_enum(ctx, tab, len);

    assert(JS_GetOwnPropertyNamesInternal(ctx, &tab, &len, obj, JS_GPN_SYMBOL_MASK) == 0);
    assert(len == 2 && tab[0].atom == a_sym1 && tab[1].atom == a_sym2);
    js_free_prop_enum(ctx, tab, len);

    test_fail_atom_uint32 = true;
    assert(JS_GetOwnPropertyNamesInternal(ctx, &tab, &len, obj, JS_GPN_STRING_MASK) == 0);
    assert(len == 4 && tab[0].atom == a_idx2 && tab[1].atom == a_idx5 && !JS_HasException(ctx));
    js_free_prop_enum(ctx, tab, len);

    JSObject *big_obj = make_plain_object(ctx, ValueNull);
    JSAtom a_big_enum = test_intern_atom("2147483650", JS_ATOM_KIND_STRING);
    JSObject_putDirect(ctx->rt, big_obj, a_sym1, JSValue_fromInt32(1), 0, NULL);
    assert(JS_DefineProperty(ctx, JSValue_fromCell(big_obj), a_big_enum, JSValue_fromInt32(9), ValueUndefined, ValueUndefined, JS_PROP_C_W_E | JS_PROP_HAS_VALUE) == true);
    assert(JS_GetOwnPropertyNamesInternal(ctx, &tab, &len, big_obj, JS_GPN_SYMBOL_MASK) == 0);
    assert(len == 1 && tab[0].atom == a_sym1 && !JS_HasException(ctx));
    js_free_prop_enum(ctx, tab, len);
    assert(JS_GetOwnPropertyNamesInternal(ctx, &tab, &len, big_obj, JS_GPN_STRING_MASK) == -1);
    assert(tab == NULL && len == 0 && JS_HasException(ctx));
    test_clear_error(ctx);
    test_fail_atom_uint32 = false;
    JS_FreeAtom(ctx, a_big_enum);

    JSObject *part_obj = make_plain_object(ctx, ValueNull);
    JSObject_putDirect(ctx->rt, part_obj, a_sym1, JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(ctx->rt, part_obj, a_sym2, JSValue_fromInt32(2), 0, NULL);
    JSObject_putDirect(ctx->rt, part_obj, a_str1, JSValue_fromInt32(3), 0, NULL);
    JSObject_putDirect(ctx->rt, part_obj, a_str2, JSValue_fromInt32(4), 0, NULL);
    assert(JS_GetOwnPropertyNamesInternal(ctx, &tab, &len, part_obj, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) == 0);
    assert(len == 4 && tab[0].atom == a_str1 && tab[1].atom == a_str2 && tab[2].atom == a_sym1 && tab[3].atom == a_sym2);
    js_free_prop_enum(ctx, tab, len);

    JSObject *proxy = test_alloc_cell(sizeof(JSObject) + 4 * sizeof(JSValue));
    Structure *ps = Structure_create(ctx->rt, ctx, ValueNull, (TypeInfo){ ProxyObjectType, OverridesGetOwnPropertySlot | OverridesGetOwnPropertyNames }, &proxy_info, 0, 4);
    JSCell_initialize(&proxy->cell, ps);
    JSObject_putDirect(ctx->rt, proxy, a_str2, JSValue_fromInt32(2), DontEnum, NULL);
    JSObject_putDirect(ctx->rt, proxy, a_sym1, JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(ctx->rt, proxy, a_str1, JSValue_fromInt32(3), 0, NULL);
    exotic_trap_names[0] = a_str2;
    exotic_trap_names[1] = a_sym1;
    exotic_trap_names[2] = a_str1;
    exotic_trap_name_count = 3;
    exotic_own_prop_calls = 0;
    exotic_throw_on_second_own_prop = false;

    assert(JS_GetOwnPropertyNamesInternal(ctx, &tab, &len, proxy, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | JS_GPN_ENUM_ONLY) == 0);
    assert(len == 2 && tab[0].atom == a_sym1 && tab[1].atom == a_str1);
    js_free_prop_enum(ctx, tab, len);

    int ref_str2 = test_atoms[a_str2].refcount;
    int ref_sym1 = test_atoms[a_sym1].refcount;
    int ref_str1 = test_atoms[a_str1].refcount;
    exotic_own_prop_calls = 0;
    exotic_throw_on_second_own_prop = true;
    assert(JS_GetOwnPropertyNamesInternal(ctx, &tab, &len, proxy, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | JS_GPN_ENUM_ONLY) == -1);
    assert(JS_HasException(ctx) && test_atoms[a_str2].refcount == ref_str2 && test_atoms[a_sym1].refcount == ref_sym1 && test_atoms[a_str1].refcount == ref_str1);
    test_clear_error(ctx);
    exotic_throw_on_second_own_prop = false;

    JS_FreeAtom(ctx, a_str1);
    JS_FreeAtom(ctx, a_str2);
    JS_FreeAtom(ctx, a_sym1);
    JS_FreeAtom(ctx, a_sym2);
}

static void test_static_tables_and_autoinit(JSContext *ctx)
{
    static const JSCFunctionListEntry sub_entries[] = {
        JS_PROP_INT32_DEF("inner", 1, JS_PROP_C_W_E),
    };
    static const JSCFunctionListEntry entries[] = {
        JS_PROP_STRING_DEF("s", "hello", JS_PROP_C_W_E),
        JS_CFUNC_DEF("fn", 1, sample_cfunc),
        JS_CFUNC_MAGIC_DEF("libfn", 0, sample_cfunc_magic, 77),
        JS_OBJECT_DEF("sub", sub_entries, 1, JS_PROP_C_W_E),
        { "late", JS_PROP_C_W_E, JS_DEF_LATE, 0, { .u64 = (uint64_t)(uintptr_t)sample_late_fn } },
        JS_PROP_INT32_DEF("i32", 42, JS_PROP_C_W_E),
        JS_PROP_INT64_DEF("i64", 1000, JS_PROP_C_W_E),
        JS_PROP_DOUBLE_DEF("f64", 2.5, JS_PROP_C_W_E),
        JS_PROP_UNDEFINED_DEF("u", JS_PROP_C_W_E),
        JS_PROP_BOOL_DEF("b", 1, JS_PROP_C_W_E),
        JS_PROP_SYMBOL_DEF("sym", JS_ATOM_Symbol_toStringTag, JS_PROP_C_W_E),
        JS_CGETSET_DEF("gs", (JSValue (*)(JSContext *, JSValueConst))(void *)sample_getter, (JSValue (*)(JSContext *, JSValueConst, JSValueConst))(void *)sample_setter),
        JS_ALIAS_DEF("alias_i32", "i32"),
    };

    assert(JS_SetPropertyFunctionList(ctx, ValueNull, entries, 1) == -1);
    assert(JS_HasException(ctx));
    test_clear_error(ctx);

    JSObject *obj = make_plain_object(ctx, ValueNull);
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(obj), entries, (int)countof(entries)) == 0);

    JSAtom a_i32 = test_intern_atom("i32", JS_ATOM_KIND_STRING);
    JSAtom a_alias = test_intern_atom("alias_i32", JS_ATOM_KIND_STRING);
    JSAtom a_late = test_intern_atom("late", JS_ATOM_KIND_STRING);
    JSAtom a_libfn = test_intern_atom("libfn", JS_ATOM_KIND_STRING);
    JSAtom a_fn = test_intern_atom("fn", JS_ATOM_KIND_STRING);
    JSAtom a_s = test_intern_atom("s", JS_ATOM_KIND_STRING);
    JSAtom a_b = test_intern_atom("b", JS_ATOM_KIND_STRING);
    JSAtom a_f64 = test_intern_atom("f64", JS_ATOM_KIND_STRING);
    JSAtom a_u = test_intern_atom("u", JS_ATOM_KIND_STRING);
    JSAtom a_gs = test_intern_atom("gs", JS_ATOM_KIND_STRING);

    test_late_calls = 0;
    int pflags = 0;
    assert(JS_GetOwnPropertyInternal2(ctx, NULL, obj, a_late, &pflags) == true);
    assert(test_late_calls == 0 && (pflags & JS_PROP_C_W_E) == JS_PROP_C_W_E);
    assert(JS_HasProperty(ctx, JSValue_fromCell(obj), a_late) == true);
    assert(test_late_calls == 0);
    JSObject *child_of_late = make_plain_object(ctx, JSValue_fromCell(obj));
    assert(JS_HasProperty(ctx, JSValue_fromCell(child_of_late), a_late) == true);
    assert(test_late_calls == 0);

    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_alias) == JSValue_fromInt32(42));
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_late) == JSValue_fromInt32(555));
    assert(test_late_calls == 1);
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_late) == JSValue_fromInt32(555));
    assert(test_late_calls == 1);
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_libfn) == JSValue_fromInt32(770));
    assert(JS_IsFunction(ctx, JS_GetProperty(ctx, JSValue_fromCell(obj), a_fn)));
    assert(js_is_string(JS_GetProperty(ctx, JSValue_fromCell(obj), a_s)));
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_b) == ValueTrue);
    assert(JSValue_asDouble(JS_GetProperty(ctx, JSValue_fromCell(obj), a_f64)) == 2.5);
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_u) == JS_UNDEFINED);
    assert(JS_GetProperty(ctx, JSValue_fromCell(obj), a_gs) == JSValue_fromInt32(99));

    assert(JS_DefineAutoInitProperty(ctx, ValueNull, JS_ATOM_NULL, JS_AUTOINIT_ID_BYTECODE, (void *)(uintptr_t)JS_BUILTIN_ARRAY_FROMASYNC, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) == false);
    JSObject *holder = make_plain_object(ctx, ValueNull);
    assert(JS_DefineAutoInitProperty(ctx, JSValue_fromCell(holder), JS_ATOM_NULL, JS_AUTOINIT_ID_BYTECODE, (void *)(uintptr_t)JS_BUILTIN_ARRAY_FROMASYNC, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) == true);
    JSAtom a_fromAsync = test_intern_atom("fromAsync", JS_ATOM_KIND_STRING);
    test_late_bytecode_calls = 0;
    assert(JS_HasProperty(ctx, JSValue_fromCell(holder), a_fromAsync) == true && test_late_bytecode_calls == 0);
    assert(JS_GetProperty(ctx, JSValue_fromCell(holder), a_fromAsync) == JSValue_fromInt32(1000 + JS_BUILTIN_ARRAY_FROMASYNC));
    assert(test_late_bytecode_calls == 1);

    JSObject *pop_ctor = (JSObject *)JSValue_asCell(JS_NewCFunction4(ctx, sample_cfunc, JS_ATOM_empty_string, 0, JS_CFUNC_constructor, 0, ctx->function_proto, 0));
    JSAtom a_from = test_intern_atom("from", JS_ATOM_KIND_STRING);
    JSAtom a_zip = test_intern_atom("zip", JS_ATOM_KIND_STRING);
    JSObject_putDirect(ctx->rt, pop_ctor, a_from, JSValue_fromInt32(1), 0, NULL);
    test_late_bytecode_calls = 0;
    test_last_bytecode_ctx = NULL;
    test_helper_proto_ready = false;
    test_bytecode_saw_helper_proto = false;
    assert(JS_DefineAutoInitProperty(ctx, JSValue_fromCell(pop_ctor), JS_ATOM_NULL, JS_AUTOINIT_ID_BYTECODE, (void *)(uintptr_t)JS_BUILTIN_ITERATOR_ZIP, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) == true);
    assert(test_late_bytecode_calls == 0);
    assert(JS_HasProperty(ctx, JSValue_fromCell(pop_ctor), a_zip) == true && test_late_bytecode_calls == 0);
    JSPropertyEnum *ptab = NULL;
    uint32_t plen = 0;
    assert(JS_GetOwnPropertyNamesInternal(ctx, &ptab, &plen, pop_ctor, JS_GPN_STRING_MASK) == 0);
    assert(plen == 2 && ptab[0].atom == a_from && ptab[1].atom == a_zip && test_late_bytecode_calls == 0);
    js_free_prop_enum(ctx, ptab, plen);
    test_helper_proto_ready = true;
    assert(JS_GetProperty(&test_other_realm, JSValue_fromCell(pop_ctor), a_zip) == JSValue_fromInt32(1000 + JS_BUILTIN_ITERATOR_ZIP));
    assert(test_late_bytecode_calls == 1 && test_last_bytecode_ctx == ctx && test_bytecode_saw_helper_proto == true);
    assert(JS_GetProperty(ctx, JSValue_fromCell(pop_ctor), a_zip) == JSValue_fromInt32(1000 + JS_BUILTIN_ITERATOR_ZIP));
    assert(test_late_bytecode_calls == 1);

    JSObject *mixed_late = make_plain_object(ctx, ValueNull);
    static const JSCFunctionListEntry mixed_entries[] = {
        JS_PROP_INT32_DEF("pre_i", 1, JS_PROP_C_W_E),
        { "mid_late", JS_PROP_C_W_E, JS_DEF_LATE, 0, { .u64 = (uint64_t)(uintptr_t)sample_late_fn } },
        JS_PROP_INT32_DEF("post_i", 2, JS_PROP_C_W_E),
    };
    JSAtom a_pre_i = test_intern_atom("pre_i", JS_ATOM_KIND_STRING);
    JSAtom a_mid_late = test_intern_atom("mid_late", JS_ATOM_KIND_STRING);
    JSAtom a_post_i = test_intern_atom("post_i", JS_ATOM_KIND_STRING);
    test_late_calls = 0;
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(mixed_late), mixed_entries, 3) == 0);
    assert(test_late_calls == 0);
    assert(JS_HasProperty(ctx, JSValue_fromCell(mixed_late), a_mid_late) == true && test_late_calls == 0);
    assert(JS_GetOwnPropertyNamesInternal(ctx, &ptab, &plen, mixed_late, JS_GPN_STRING_MASK) == 0);
    assert(plen == 3 && ptab[0].atom == a_pre_i && ptab[1].atom == a_mid_late && ptab[2].atom == a_post_i && test_late_calls == 0);
    js_free_prop_enum(ctx, ptab, plen);
    JSObject *heir = make_plain_object(ctx, JSValue_fromCell(mixed_late));
    assert(JS_SetPropertyInternal2(ctx, JSValue_fromCell(heir), a_mid_late, JSValue_fromInt32(88), JSValue_fromCell(heir), JS_PROP_THROW) == true);
    assert(JS_GetProperty(ctx, JSValue_fromCell(heir), a_mid_late) == JSValue_fromInt32(88));
    assert(JS_GetProperty(ctx, JSValue_fromCell(mixed_late), a_mid_late) == JSValue_fromInt32(555));
    assert(test_late_calls == 1);
    JS_FreeAtom(ctx, a_from);
    JS_FreeAtom(ctx, a_zip);
    JS_FreeAtom(ctx, a_pre_i);
    JS_FreeAtom(ctx, a_mid_late);
    JS_FreeAtom(ctx, a_post_i);

    JSObject *ord_obj = make_plain_object(ctx, ValueNull);
    JSAtom a_first = test_intern_atom("first", JS_ATOM_KIND_STRING);
    JSAtom a_second = test_intern_atom("second", JS_ATOM_KIND_STRING);
    JSObject_putDirect(ctx->rt, ord_obj, a_first, JSValue_fromInt32(1), 0, NULL);
    static const JSCFunctionListEntry second_list[] = {
        JS_PROP_INT32_DEF("second", 2, JS_PROP_C_W_E),
    };
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(ord_obj), second_list, 1) == 0);
    JSPropertyEnum *ftab = NULL;
    uint32_t flen = 0;
    assert(JS_GetOwnPropertyNamesInternal(ctx, &ftab, &flen, ord_obj, JS_GPN_STRING_MASK) == 0);
    assert(flen == 2 && ftab[0].atom == a_first && ftab[1].atom == a_second);
    js_free_prop_enum(ctx, ftab, flen);
    assert(JS_GetProperty(ctx, JSValue_fromCell(ord_obj), a_second) == JSValue_fromInt32(2));

    JSObject *reify_obj = make_plain_object(ctx, ValueNull);
    static const JSCFunctionListEntry drop_list[] = {
        JS_PROP_STRING_DEF("drop", "gone", JS_PROP_C_W_E),
    };
    static const JSCFunctionListEntry keep_list[] = {
        JS_PROP_STRING_DEF("keep", "stay", JS_PROP_C_W_E),
    };
    JSAtom a_drop = test_intern_atom("drop", JS_ATOM_KIND_STRING);
    JSAtom a_keep = test_intern_atom("keep", JS_ATOM_KIND_STRING);
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(reify_obj), drop_list, 1) == 0);
    DeletePropertySlot rdslot;
    assert(JSObject_deleteProperty(ctx, reify_obj, a_drop, &rdslot) == true);
    assert(JS_HasProperty(ctx, JSValue_fromCell(reify_obj), a_drop) == false);
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(reify_obj), keep_list, 1) == 0);
    assert(JS_HasProperty(ctx, JSValue_fromCell(reify_obj), a_drop) == false);
    assert(JS_GetProperty(ctx, JSValue_fromCell(reify_obj), a_drop) == JS_UNDEFINED);
    JSValue keep_val = JS_GetProperty(ctx, JSValue_fromCell(reify_obj), a_keep);
    assert(js_is_string(keep_val) && strcmp(JS_ToCStringLen(ctx, NULL, keep_val), "stay") == 0);

    JSObject *sealed_obj = make_plain_object(ctx, ValueNull);
    assert(JS_PreventExtensions(ctx, JSValue_fromCell(sealed_obj)) == true);
    static const JSCFunctionListEntry denied_list[] = {
        JS_PROP_INT32_DEF("denied", 99, JS_PROP_C_W_E),
    };
    JSAtom a_denied = test_intern_atom("denied", JS_ATOM_KIND_STRING);
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(sealed_obj), denied_list, 1) == 0);
    assert(JS_HasProperty(ctx, JSValue_fromCell(sealed_obj), a_denied) == false);
    assert(JS_GetOwnPropertyNamesInternal(ctx, &ftab, &flen, sealed_obj, JS_GPN_STRING_MASK) == 0);
    assert(flen == 0);
    js_free_prop_enum(ctx, ftab, flen);

    JSObject *fwd_obj = make_plain_object(ctx, ValueNull);
    static const JSCFunctionListEntry fwd_list[] = {
        JS_ALIAS_DEF("fwd_a", "fwd_b"),
        JS_PROP_INT32_DEF("fwd_b", 42, JS_PROP_C_W_E),
    };
    JSAtom a_fwd_a = test_intern_atom("fwd_a", JS_ATOM_KIND_STRING);
    JSAtom a_fwd_b = test_intern_atom("fwd_b", JS_ATOM_KIND_STRING);
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(fwd_obj), fwd_list, 2) == 0);
    assert(JS_GetProperty(ctx, JSValue_fromCell(fwd_obj), a_fwd_a) == JS_UNDEFINED);
    assert(JS_GetProperty(ctx, JSValue_fromCell(fwd_obj), a_fwd_b) == JSValue_fromInt32(42));
    assert(JS_GetOwnPropertyNamesInternal(ctx, &ftab, &flen, fwd_obj, JS_GPN_STRING_MASK) == 0);
    assert(flen == 2 && ftab[0].atom == a_fwd_a && ftab[1].atom == a_fwd_b);
    js_free_prop_enum(ctx, ftab, flen);

    JSObject *col_obj = make_plain_object(ctx, ValueNull);
    static const JSCFunctionListEntry ro_stat_list[] = {
        JS_PROP_STRING_DEF("ro_stat", "orig", JS_PROP_ENUMERABLE),
    };
    static const JSCFunctionListEntry col_list[] = {
        JS_PROP_STRING_DEF("ro_stat", "over", JS_PROP_C_W_E),
        JS_PROP_STRING_DEF("extra", "more", JS_PROP_C_W_E),
    };
    JSAtom a_ro_stat = test_intern_atom("ro_stat", JS_ATOM_KIND_STRING);
    JSAtom a_extra = test_intern_atom("extra", JS_ATOM_KIND_STRING);
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(col_obj), ro_stat_list, 1) == 0);
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(col_obj), col_list, 2) == 0);
    JSValue ro_v = JS_GetProperty(ctx, JSValue_fromCell(col_obj), a_ro_stat);
    assert(js_is_string(ro_v) && strcmp(JS_ToCStringLen(ctx, NULL, ro_v), "orig") == 0);
    JSValue ex_v = JS_GetProperty(ctx, JSValue_fromCell(col_obj), a_extra);
    assert(js_is_string(ex_v) && strcmp(JS_ToCStringLen(ctx, NULL, ex_v), "more") == 0);

    JSObject *dup_obj = make_plain_object(ctx, ValueNull);
    static const JSCFunctionListEntry dup_list[] = {
        JS_PROP_STRING_DEF("dup_x", "first_x", JS_PROP_ENUMERABLE),
        JS_PROP_STRING_DEF("dup_y", "mid_y", JS_PROP_C_W_E),
        JS_PROP_STRING_DEF("dup_x", "second_x", JS_PROP_C_W_E),
    };
    JSAtom a_dup_x = test_intern_atom("dup_x", JS_ATOM_KIND_STRING);
    JSAtom a_dup_y = test_intern_atom("dup_y", JS_ATOM_KIND_STRING);
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(dup_obj), dup_list, 3) == 0);
    JSValue dup_v = JS_GetProperty(ctx, JSValue_fromCell(dup_obj), a_dup_x);
    assert(js_is_string(dup_v) && strcmp(JS_ToCStringLen(ctx, NULL, dup_v), "first_x") == 0);
    assert(JS_GetOwnPropertyNamesInternal(ctx, &ftab, &flen, dup_obj, JS_GPN_STRING_MASK) == 0);
    assert(flen == 2 && ftab[0].atom == a_dup_x && ftab[1].atom == a_dup_y);
    js_free_prop_enum(ctx, ftab, flen);

    JSObject *stack_obj = make_plain_object(ctx, ValueNull);
    JSCFunctionListEntry stack_list[1] = {
        JS_PROP_INT32_DEF("stack_v", 123, JS_PROP_C_W_E),
    };
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(stack_obj), stack_list, 1) == 0);
    memset(stack_list, 0x55, sizeof stack_list);
    JSAtom a_stack_v = test_intern_atom("stack_v", JS_ATOM_KIND_STRING);
    assert(JS_GetProperty(ctx, JSValue_fromCell(stack_obj), a_stack_v) == JSValue_fromInt32(123));

    JSObject *alias_ex = test_alloc_cell(sizeof(JSObject) + 4 * sizeof(JSValue));
    Structure *alias_ex_s = Structure_create(ctx->rt, ctx, ValueNull, (TypeInfo){ ObjectType, OverridesGetOwnPropertySlot }, &exotic_class_info, 0, 4);
    JSCell_initialize(&alias_ex->cell, alias_ex_s);
    static const JSCFunctionListEntry bad_alias_list[] = {
        JS_ALIAS_DEF("fail_dst", "fail_alias_src"),
    };
    exotic_own_prop_calls = 0;
    test_fail_static_name = "fail_alias_src";
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(alias_ex), bad_alias_list, 1) == -1);
    assert(JS_HasException(ctx) && exotic_own_prop_calls == 0);
    test_fail_static_name = NULL;
    test_clear_error(ctx);

    JS_FreeAtom(ctx, a_dup_x);
    JS_FreeAtom(ctx, a_dup_y);
    JS_FreeAtom(ctx, a_stack_v);

    JS_FreeAtom(ctx, a_i32);
    JS_FreeAtom(ctx, a_alias);
    JS_FreeAtom(ctx, a_late);
    JS_FreeAtom(ctx, a_libfn);
    JS_FreeAtom(ctx, a_fn);
    JS_FreeAtom(ctx, a_s);
    JS_FreeAtom(ctx, a_b);
    JS_FreeAtom(ctx, a_f64);
    JS_FreeAtom(ctx, a_u);
    JS_FreeAtom(ctx, a_gs);
    JS_FreeAtom(ctx, a_fromAsync);
    JS_FreeAtom(ctx, a_first);
    JS_FreeAtom(ctx, a_second);
    JS_FreeAtom(ctx, a_drop);
    JS_FreeAtom(ctx, a_keep);
    JS_FreeAtom(ctx, a_denied);
    JS_FreeAtom(ctx, a_fwd_a);
    JS_FreeAtom(ctx, a_fwd_b);
    JS_FreeAtom(ctx, a_ro_stat);
    JS_FreeAtom(ctx, a_extra);
}

static void test_extensibility_proto_seal_instanceof(JSContext *ctx)
{
    JSObject *a = make_plain_object(ctx, ValueNull);
    JSObject *b = make_plain_object(ctx, ValueNull);

    assert(JS_IsExtensible(ctx, ValueNull) == false);
    assert(JS_IsExtensible(ctx, JSValue_fromCell(a)) == true);
    assert(JS_SetPrototypeInternal(ctx, JSValue_fromCell(a), JSValue_fromCell(b), true) == true);
    assert(JS_GetPrototype(ctx, JSValue_fromCell(a)) == JSValue_fromCell(b));

    assert(JS_SetPrototypeInternal(ctx, JSValue_fromCell(b), JSValue_fromCell(a), true) == -1);
    assert(strstr(test_last_error, "circular"));
    test_clear_error(ctx);
    assert(JS_SetPrototypeInternal(ctx, JSValue_fromCell(b), JSValue_fromCell(a), false) == false);

    assert(JS_PreventExtensions(ctx, ValueNull) == false);
    assert(JS_PreventExtensions(ctx, JSValue_fromCell(a)) == true);
    assert(JS_IsExtensible(ctx, JSValue_fromCell(a)) == false);
    assert(JS_SetPrototypeInternal(ctx, JSValue_fromCell(a), ValueNull, true) == -1);
    assert(strstr(test_last_error, "readonly"));
    test_clear_error(ctx);

    assert(JS_SetPrototypeInternal(ctx, ValueNull, ValueNull, true) == -1);
    test_clear_error(ctx);
    assert(JS_SetPrototypeInternal(ctx, JSValue_fromInt32(1), ValueNull, true) == true);
    assert(JS_SetPrototypeInternal(ctx, JSValue_fromInt32(1), ValueNull, false) == -1);
    test_clear_error(ctx);

    test_proto_number = JSValue_fromCell(b);
    assert(JS_GetPrototype(ctx, JSValue_fromInt32(7)) == JSValue_fromCell(b));

    JSObject *ord = make_plain_object(ctx, ValueNull);
    JSAtom a_k = test_intern_atom("k", JS_ATOM_KIND_STRING);
    JSObject_putDirect(ctx->rt, ord, a_k, JSValue_fromInt32(5), 0, NULL);
    JSValue argv_ord[1] = { JSValue_fromCell(ord) };
    assert(js_object_seal(ctx, ValueUndefined, 1, argv_ord, 1) == JSValue_fromCell(ord));
    assert(JS_IsExtensible(ctx, JSValue_fromCell(ord)) == false);
    int pf = 0;
    assert(JS_GetOwnPropertyInternal2(ctx, NULL, ord, a_k, &pf) == true);
    assert(!(pf & JS_PROP_CONFIGURABLE) && !(pf & JS_PROP_WRITABLE));

    JSValue argv_prim[1] = { JSValue_fromInt32(9) };
    assert(js_object_seal(ctx, ValueUndefined, 1, argv_prim, 0) == JSValue_fromInt32(9));

    JSObject *mns = test_alloc_cell(sizeof(JSObject));
    JSCell_initialize(&mns->cell, test_module_ns_structure);
    JSValue argv_mns[1] = { JSValue_fromCell(mns) };
    assert(js_object_seal(ctx, ValueUndefined, 1, argv_mns, 1) == JS_EXCEPTION);
    assert(strstr(test_last_error, "module namespace"));
    test_clear_error(ctx);

    JSObject *ex_obj = test_alloc_cell(sizeof(JSObject) + 4 * sizeof(JSValue));
    Structure *ex_s = Structure_create(ctx->rt, ctx, ValueNull, (TypeInfo){ ObjectType, OverridesGetOwnPropertySlot | OverridesGetOwnPropertyNames }, &exotic_class_info, 0, 4);
    JSCell_initialize(&ex_obj->cell, ex_s);
    JSObject_putDirect(ctx->rt, ex_obj, a_k, JSValue_fromInt32(1), 0, NULL);
    exotic_trap_names[0] = a_k;
    exotic_trap_name_count = 1;
    exotic_own_prop_calls = 0;
    exotic_define_called = false;
    exotic_prevent_ext_result = true;
    test_poll_round_stop_at = 0;
    test_poll_round_calls = 0;
    JSValue argv_ex[1] = { JSValue_fromCell(ex_obj) };
    assert(js_object_seal(ctx, ValueUndefined, 1, argv_ex, 1) == JS_EXCEPTION);
    assert(test_poll_round_calls == 1 && exotic_own_prop_calls == 0);
    test_clear_error(ctx);
    test_poll_round_stop_at = -1;

    exotic_prevent_ext_result = false;
    assert(js_object_seal(ctx, ValueUndefined, 1, argv_ex, 0) == JS_EXCEPTION);
    assert(strstr(test_last_error, "Unable to prevent extension"));
    test_clear_error(ctx);
    exotic_prevent_ext_result = true;

    JSObject *ex_vanish = test_alloc_cell(sizeof(JSObject) + 4 * sizeof(JSValue));
    Structure *ex_vs = Structure_create(ctx->rt, ctx, ValueNull, (TypeInfo){ ObjectType, OverridesGetOwnPropertySlot | OverridesGetOwnPropertyNames }, &exotic_class_info, 0, 4);
    JSCell_initialize(&ex_vanish->cell, ex_vs);
    JSAtom a_vanish = test_intern_atom("vanished", JS_ATOM_KIND_STRING);
    exotic_trap_names[0] = a_vanish;
    exotic_trap_name_count = 1;
    exotic_define_calls = 0;
    JSValue argv_ev[1] = { JSValue_fromCell(ex_vanish) };
    assert(js_object_seal(ctx, ValueUndefined, 1, argv_ev, 1) == JSValue_fromCell(ex_vanish));
    assert(exotic_define_calls == 0);

    JSObject *ex_ro = test_alloc_cell(sizeof(JSObject) + 4 * sizeof(JSValue));
    Structure *ex_ros = Structure_create(ctx->rt, ctx, ValueNull, (TypeInfo){ ObjectType, OverridesGetOwnPropertySlot | OverridesGetOwnPropertyNames }, &exotic_class_info, 0, 4);
    JSCell_initialize(&ex_ro->cell, ex_ros);
    JSAtom a_ro_k = test_intern_atom("ro_k", JS_ATOM_KIND_STRING);
    JSObject_putDirect(ctx->rt, ex_ro, a_ro_k, JSValue_fromInt32(7), ReadOnly, NULL);
    exotic_trap_names[0] = a_ro_k;
    exotic_trap_name_count = 1;
    exotic_define_calls = 0;
    exotic_last_define_present = 0;
    JSValue argv_ero[1] = { JSValue_fromCell(ex_ro) };
    assert(js_object_seal(ctx, ValueUndefined, 1, argv_ero, 1) == JSValue_fromCell(ex_ro));
    assert(exotic_define_calls == 1 && (exotic_last_define_present & (Descriptor_hasConfigurable | Descriptor_hasWritable)) == (Descriptor_hasConfigurable | Descriptor_hasWritable));
    JS_FreeAtom(ctx, a_vanish);
    JS_FreeAtom(ctx, a_ro_k);

    JSObject *ctor = (JSObject *)JSValue_asCell(JS_NewCFunction4(ctx, sample_cfunc, JS_ATOM_empty_string, 0, JS_CFUNC_constructor, 0, ctx->function_proto, 0));
    JSCell *ctor_exec = JSFunction_executable((JSFunction *)(void *)ctor);
    JSScope *ctor_scope = ((JSFunction *)(void *)ctor)->scopeChain;
    JSObject *ctor_proto = make_plain_object(ctx, ValueNull);
    JSObject *inst = make_plain_object(ctx, JSValue_fromCell(ctor_proto));
    JSObject_putDirect(ctx->rt, ctor, JS_ATOM_prototype, JSValue_fromCell(ctor_proto), 0, NULL);
    assert(JSFunction_executable((JSFunction *)(void *)ctor) == ctor_exec && ((JSFunction *)(void *)ctor)->scopeChain == ctor_scope);

    assert(JS_IsFunction(ctx, JSValue_fromCell(ctor)) == true);
    assert(JS_IsConstructor(ctx, JSValue_fromCell(ctor)) == true);
    assert(JS_SetConstructorBit(ctx, JSValue_fromCell(ctor), false) == true);
    assert(JS_IsConstructor(ctx, JSValue_fromCell(ctor)) == false);
    assert(JS_SetConstructorBit(ctx, JSValue_fromCell(ctor), true) == true);
    assert(JS_IsConstructor(ctx, JSValue_fromCell(ctor)) == true);
    assert(JS_IsCFunction(ctx, JSValue_fromCell(ctor), sample_cfunc, 0) == true);
    assert(JS_IsCFunction(ctx, JSValue_fromCell(ctor), sample_cfunc, 1) == false);
    JSValue plain_fn = JS_NewCFunction4(ctx, sample_cfunc, JS_ATOM_empty_string, 0, JS_CFUNC_generic, 0, ctx->function_proto, 0);
    assert(JS_IsConstructor(ctx, plain_fn) == false);

    assert(JS_IsInstanceOf(ctx, JSValue_fromCell(inst), JSValue_fromCell(ctor)) == true);
    assert(JS_IsInstanceOf(ctx, JSValue_fromCell(a), JSValue_fromCell(ctor)) == false);
    assert(JS_IsInstanceOf(ctx, JSValue_fromInt32(1), JSValue_fromCell(ctor)) == false);
    assert(JS_IsInstanceOf(ctx, JSValue_fromCell(inst), JSValue_fromInt32(1)) == -1);
    test_clear_error(ctx);

    JSBoundFunction *bound = test_alloc_cell(sizeof *bound);
    JSCell_initialize(&bound->function.object.cell, test_bound_function_structure);
    bound->targetFunction = ctor;
    assert(JS_IsInstanceOf(ctx, JSValue_fromCell(inst), JSValue_fromCell(bound)) == true);
    test_stack_overflow = true;
    assert(JS_IsInstanceOf(ctx, JSValue_fromCell(inst), JSValue_fromCell(bound)) == -1);
    assert(strstr(test_last_error, "stack overflow"));
    test_clear_error(ctx);
    test_stack_overflow = false;

    JSValue same_realm_hi = JS_NewCFunction4(ctx, js_function_hasInstance, JS_ATOM_empty_string, 1, JS_CFUNC_generic, 0, ctx->function_proto, 0);
    JSObject_putDirect(ctx->rt, ctor, JS_ATOM_Symbol_hasInstance, same_realm_hi, 0, NULL);
    assert(JSFunction_executable((JSFunction *)(void *)ctor) == ctor_exec && ((JSFunction *)(void *)ctor)->scopeChain == ctor_scope);
    test_custom_call_count = 0;
    assert(JS_IsInstanceOf(ctx, JSValue_fromCell(inst), JSValue_fromCell(ctor)) == true);
    assert(test_custom_call_count == 0);

    JSObject *non_fn = make_plain_object(ctx, ValueNull);
    JSObject_putDirect(ctx->rt, non_fn, JS_ATOM_Symbol_hasInstance, same_realm_hi, 0, NULL);
    assert(JS_IsInstanceOf(ctx, JSValue_fromCell(inst), JSValue_fromCell(non_fn)) == false);
    assert(!JS_HasException(ctx));
    assert(JS_IsInstanceOf(ctx, JSValue_fromCell(inst), JSValue_fromCell(a)) == -1);
    assert(strstr(test_last_error, "is not a function"));
    test_clear_error(ctx);

    JSObject *other_fn = (JSObject *)JSValue_asCell(JS_NewCFunction4(&test_other_realm, js_function_hasInstance, JS_ATOM_empty_string, 1, JS_CFUNC_generic, 0, ctx->function_proto, 0));
    Structure *other_fn_s = Structure_create(ctx->rt, &test_other_realm, ValueNull, (TypeInfo){ JSFunctionType, OverridesGetOwnPropertySlot | OverridesPut | OverridesGetOwnPropertyNames }, &func_info, 0, 0);
    JSCell_initialize(&other_fn->cell, other_fn_s);
    JSObject_putDirect(ctx->rt, ctor, JS_ATOM_Symbol_hasInstance, JSValue_fromCell(other_fn), 0, NULL);
    assert(JSFunction_executable((JSFunction *)(void *)ctor) == ctor_exec && ((JSFunction *)(void *)ctor)->scopeChain == ctor_scope);
    test_custom_call_count = 0;
    assert(JS_IsInstanceOf(ctx, JSValue_fromCell(inst), JSValue_fromCell(ctor)) == true);
    assert(test_custom_call_count == 1 && test_custom_call_func == JSValue_fromCell(other_fn) && test_custom_call_this == JSValue_fromCell(ctor) && test_custom_call_argc == 1 && test_custom_call_arg0 == JSValue_fromCell(inst));

    JSValue custom_hi = JS_NewCFunction4(ctx, sample_cfunc, JS_ATOM_empty_string, 1, JS_CFUNC_generic, 0, ctx->function_proto, 0);
    JSObject_putDirect(ctx->rt, ctor, JS_ATOM_Symbol_hasInstance, custom_hi, 0, NULL);
    test_custom_call_count = 0;
    test_custom_call_return = ValueFalse;
    assert(JS_IsInstanceOf(ctx, JSValue_fromCell(inst), JSValue_fromCell(ctor)) == false);
    assert(test_custom_call_count == 1 && test_custom_call_func == custom_hi && test_custom_call_this == JSValue_fromCell(ctor) && test_custom_call_argc == 1 && test_custom_call_arg0 == JSValue_fromCell(inst));

    JSObject_putDirect(ctx->rt, ctor, JS_ATOM_Symbol_hasInstance, JSValue_fromInt32(5), 0, NULL);
    assert(JS_IsInstanceOf(ctx, JSValue_fromCell(inst), JSValue_fromCell(ctor)) == -1);
    assert(strstr(test_last_error, "hasInstance"));
    test_clear_error(ctx);

    JSObject *err = test_alloc_cell(sizeof(JSObject));
    JSCell_initialize(&err->cell, test_error_structure);
    assert(JS_IsUncatchableError(JSValue_fromCell(err)) == false);
    js_set_uncatchable_error(JSValue_fromCell(err), true);
    assert(JS_IsUncatchableError(JSValue_fromCell(err)) == true);
    ctx->rt->fields.exception = &err->cell;
    JS_ResetUncatchableError(ctx);
    assert(JS_IsUncatchableError(JSValue_fromCell(err)) == false);
    test_clear_error(ctx);

    JS_FreeAtom(ctx, a_k);
}

static void test_opaques_class_name_and_fast_array(JSContext *ctx)
{
    JSHostObject *host = test_alloc_cell(sizeof *host);
    JSCell_initialize(&host->object.cell, test_host_structure);
    int payload = 1234;
    assert(JS_SetOpaque(JSValue_fromCell(host), &payload) == 0);
    assert(JS_GetOpaque(JSValue_fromCell(host), test_host_class.info.classID) == &payload);
    assert(JS_GetOpaque(JSValue_fromCell(host), JS_CLASS_OBJECT) == NULL);
    assert(JS_GetOpaque2(ctx, JSValue_fromCell(host), test_host_class.info.classID) == &payload);
    JSClassID cid = 0;
    assert(JS_GetAnyOpaque(JSValue_fromCell(host), &cid) == &payload && cid == test_host_class.info.classID);

    int payload2 = 5678;
    JS_SetOpaqueInternal(JSValue_fromCell(host), &payload2);
    assert(JS_GetOpaque(JSValue_fromCell(host), test_host_class.info.classID) == &payload2);

    JSObject *plain = make_plain_object(ctx, ValueNull);
    assert(JS_SetOpaque(JSValue_fromCell(plain), &payload) == -1);
    assert(JS_GetOpaque(JSValue_fromCell(plain), JS_CLASS_OBJECT) == NULL);
    assert(JS_GetOpaque2(ctx, JSValue_fromCell(plain), JS_CLASS_OBJECT) == NULL && strstr(test_last_error, "invalid class"));
    test_clear_error(ctx);
    cid = 999;
    assert(JS_GetAnyOpaque(JSValue_fromCell(plain), &cid) == NULL && cid == JS_CLASS_OBJECT);
    cid = 999;
    assert(JS_GetAnyOpaque(ValueUndefined, &cid) == NULL && cid == 0);

    assert(JS_GetOpaque2(ctx, ValueNull, JS_CLASS_WEAKMAP) == NULL && strstr(test_last_error, "WeakMap"));
    test_clear_error(ctx);
    assert(JS_GetOpaque2(ctx, ValueNull, JS_CLASS_MAP) == NULL && JS_HasException(ctx));
    test_clear_error(ctx);
    assert(JS_GetOpaque2(ctx, JSValue_fromCell(plain), test_host_class.info.classID) == NULL && strstr(test_last_error, "invalid class"));
    test_clear_error(ctx);

    JSObject *proxy = test_alloc_cell(sizeof(JSObject));
    JSCell_initialize(&proxy->cell, test_proxy_structure);
    assert(strcmp(JSObject_calculatedClassName(proxy), "ProxyObject") == 0);

    JSObject *glob = test_alloc_cell(sizeof(JSObject));
    JSCell_initialize(&glob->cell, test_global_structure);
    assert(strcmp(JSObject_calculatedClassName(glob), "JSGlobalProxy") == 0);

    JSObject *target = make_plain_object(ctx, ValueNull);
    JSAtom a_widget = test_intern_atom("Widget", JS_ATOM_KIND_STRING);
    JSValue ctor = JS_NewCFunction4(ctx, sample_cfunc, a_widget, 0, JS_CFUNC_constructor, 0, ctx->function_proto, 0);
    JSObject_putDirect(ctx->rt, target, JS_ATOM_constructor, ctor, 0, NULL);
    assert(strcmp(JSObject_calculatedClassName(target), "Widget") == 0);

    JSAtom a_disp = test_intern_atom("displayName", JS_ATOM_KIND_STRING);
    JSObject_putDirect(ctx->rt, js_cell_object(ctor), a_disp, JSValue_fromCell(test_make_string("CustomWidget")), 0, NULL);
    assert(strcmp(JSObject_calculatedClassName(target), "CustomWidget") == 0);

    JSAtom a_script_cls = test_intern_atom("ScriptClass", JS_ATOM_KIND_STRING);
    UnlinkedFunctionExecutable *ufe = test_alloc_cell(sizeof *ufe);
    JSCell_initialize(&ufe->cell, test_unlinked_exec_structure);
    ufe->ecmaName = a_script_cls;
    FunctionExecutable *fe = test_alloc_cell(sizeof *fe);
    JSCell_initialize(&fe->cell, test_func_exec_structure);
    fe->unlinkedExecutable = ufe;
    JSFunction *script_ctor = test_alloc_cell(sizeof *script_ctor);
    JSCell_initialize(&script_ctor->object.cell, test_js_function_structure);
    script_ctor->executableOrRareData = (uintptr_t)&fe->cell;
    JSObject *script_inst = make_plain_object(ctx, ValueNull);
    JSObject_putDirect(ctx->rt, script_inst, JS_ATOM_constructor, JSValue_fromCell(script_ctor), 0, NULL);
    assert(strcmp(JSObject_calculatedClassName(script_inst), "ScriptClass") == 0);
    JS_FreeAtom(ctx, a_script_cls);

    JSObject *tagged = make_plain_object(ctx, ValueNull);
    JSValue obj_ctor = JS_NewCFunction4(ctx, sample_cfunc, JS_ATOM_Object, 0, JS_CFUNC_constructor, 0, ctx->function_proto, 0);
    JSObject_putDirect(ctx->rt, tagged, JS_ATOM_constructor, obj_ctor, 0, NULL);
    JSObject_putDirect(ctx->rt, tagged, JS_ATOM_Symbol_toStringTag, JSValue_fromCell(test_make_string("MyTag")), 0, NULL);
    assert(strcmp(JSObject_calculatedClassName(tagged), "MyTag") == 0);

    test_null_object_string = true;
    assert(strcmp(JSObject_calculatedClassName(target), "CustomWidget") == 0);
    assert(strcmp(JSObject_calculatedClassName(tagged), "MyTag") == 0);
    test_null_object_string = false;

    JSObject *lazy_cls = make_plain_object(ctx, ValueNull);
    static const JSCFunctionListEntry lazy_ctor_list[] = {
        { "constructor", JS_PROP_C_W_E, JS_DEF_LATE, 0, { .u64 = (uint64_t)(uintptr_t)sample_late_fn } },
    };
    assert(JS_SetPropertyFunctionList(ctx, JSValue_fromCell(lazy_cls), lazy_ctor_list, 1) == 0);
    test_late_calls = 0;
    assert(strcmp(JSObject_calculatedClassName(lazy_cls), "Object") == 0);
    assert(test_late_calls == 0 && !JS_HasException(ctx));
    JSObject *lazy_child = make_plain_object(ctx, JSValue_fromCell(lazy_cls));
    assert(strcmp(JSObject_calculatedClassName(lazy_child), "Object") == 0);
    assert(test_late_calls == 0 && !JS_HasException(ctx));

    JSInternalFieldObject *sobj = test_alloc_cell(sizeof *sobj + sizeof(JSValue));
    JSCell_initialize(&sobj->object.cell, test_string_obj_structure);
    sobj->internalFields[JSWrapperObject_WrappedValue] = JSValue_fromCell(test_make_string("abcde"));
    assert(js_string_obj_get_length(ctx, JSValue_fromCell(sobj)) == 5);

    JSAtom a_esm = test_intern_atom("__esModule", JS_ATOM_KIND_STRING);
    assert(js_is_es_module_atom(ctx->rt, a_esm) == true);
    assert(js_is_es_module_atom(ctx->rt, __JS_AtomFromUInt32(0)) == false);

    JSValue vals[2] = { JSValue_fromInt32(10), JSValue_fromInt32(20) };
    JSValue arr_v = js_new_array_of_values(ctx, 2, vals);
    assert(js_is_object(arr_v) && JSArray_length(js_cell_object(arr_v)) == 2);
    JSValue elem = ValueUndefined;
    assert(js_get_fast_array_element(ctx, js_cell_object(arr_v), 0, &elem) && elem == JSValue_fromInt32(10));
    assert(js_get_fast_array_element(ctx, js_cell_object(arr_v), 1, &elem) && elem == JSValue_fromInt32(20));
    assert(!js_get_fast_array_element(ctx, js_cell_object(arr_v), 2, &elem));

    JSObject *sparse_arr = test_alloc_cell(sizeof(JSObject));
    Structure *int32_arr_s = Structure_create(ctx->rt, ctx, ValueNull, (TypeInfo){ ArrayType, 0 }, &array_info, IsArray | Int32Shape, 0);
    JSCell_initialize(&sparse_arr->cell, int32_arr_s);
    assert(!js_get_fast_array_element(ctx, sparse_arr, 0, &elem));

    char *tight_buf = malloc(sizeof(IndexingHeader) + 2 * sizeof(JSValue));
    IndexingHeader *th = (IndexingHeader *)(void *)tight_buf;
    th->publicLength = 1000;
    th->vectorLength = 2;
    sparse_arr->butterfly = (Butterfly *)(void *)(th + 1);
    JSValue *slots = (JSValue *)(void *)sparse_arr->butterfly;
    slots[0] = JSValue_fromInt32(77);
    slots[1] = ValueEmpty;
    assert(js_get_fast_array_element(ctx, sparse_arr, 0, &elem) && elem == JSValue_fromInt32(77));
    assert(!js_get_fast_array_element(ctx, sparse_arr, 1, &elem));
    assert(!js_get_fast_array_element(ctx, sparse_arr, 2, &elem));
    assert(!js_get_fast_array_element(ctx, sparse_arr, 500, &elem));
    free(tight_buf);

    JSObject *dbl_arr = test_alloc_cell(sizeof(JSObject));
    Structure *dbl_arr_s = Structure_create(ctx->rt, ctx, ValueNull, (TypeInfo){ ArrayType, 0 }, &array_info, IsArray | DoubleShape, 0);
    JSCell_initialize(&dbl_arr->cell, dbl_arr_s);
    char *dbl_buf = malloc(sizeof(IndexingHeader) + 2 * sizeof(JSValue));
    IndexingHeader *dh = (IndexingHeader *)(void *)dbl_buf;
    dh->publicLength = 2;
    dh->vectorLength = 2;
    dbl_arr->butterfly = (Butterfly *)(void *)(dh + 1);
    double dvals[2] = { 3.5, NAN };
    memcpy(dbl_arr->butterfly, dvals, sizeof dvals);
    assert(js_get_fast_array_element(ctx, dbl_arr, 0, &elem) && JSValue_asDouble(elem) == 3.5);
    assert(!js_get_fast_array_element(ctx, dbl_arr, 1, &elem));
    free(dbl_buf);

    JSShape *sh = js_new_shape_nohash(ctx, NULL, 0, 2);
    JSValue obj_v = js_new_object_of_values(ctx, sh, vals);
    assert(js_is_object(obj_v));

    JSValue *heap_elems = js_malloc(ctx, 2 * sizeof(JSValue));
    heap_elems[0] = JSValue_fromInt32(1);
    heap_elems[1] = JSValue_fromInt32(2);
    JSValue arr_around = js_new_array_around(ctx, 2, 2, heap_elems);
    assert(js_is_object(arr_around));

    test_fail_array_create = true;
    assert(js_new_array_of_values(ctx, 2, vals) == JS_EXCEPTION);
    test_clear_error(ctx);
    test_fail_array_create = false;

    uint32_t alen = 0;
    assert(JSValue_toArrayLength(ctx, JSValue_fromInt32(5), &alen) == true && alen == 5);
    assert(JSValue_toArrayLength(ctx, JSValue_fromInt32(-1), &alen) == false);
    test_clear_error(ctx);
    JSAtom idx_atom = JSAtom_fromIndex(ctx, 2147483650u);
    assert(!__JS_AtomIsTaggedInt(idx_atom));
    JS_FreeAtom(ctx, idx_atom);

    JS_FreeAtom(ctx, a_widget);
    JS_FreeAtom(ctx, a_disp);
    JS_FreeAtom(ctx, a_esm);
}

static void cleanup_allocs(void)
{
    StaticTables_end(&test_vm);
    for (uint32_t i = 0; i < test_alloc_count; i++)
        free(test_allocs[i].ptr);
}

int main(void)
{
    setup_env();
    test_lookup_and_has(&test_realm);
    test_define_assign_delete(&test_realm);
    test_enumeration(&test_realm);
    test_static_tables_and_autoinit(&test_realm);
    test_extensibility_proto_seal_instanceof(&test_realm);
    test_opaques_class_name_and_fast_array(&test_realm);
    cleanup_allocs();
    return 0;
}

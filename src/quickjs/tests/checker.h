/// Finds what somebody has forgotten to ask. An answer that the engine remembers rests on what it compares. Whether that is all is seen here and not
/// thought out: the compiler reports every read and every write of the engine. First the answer is compared, with the code that compares it in a
/// program too, and then the function runs. What the function reads of something that was there before the call and the comparison has not read is a
/// question that nobody asks. What it writes to something that was there is an effect that the answer does not have.
///
/// So no list says which comparison stands for which memory: what the comparison reads is the list. Lists are only needed for what cannot make an
/// answer wrong, and each of them is short: what never changes as long as it lives (checker_is_fixed), and the functions that keep the heap in
/// order (checker_keeps_house).
///
/// Each read is sorted by its address and not by the way that led there. The function runs in the interpreter, because nobody reports what machine
/// code reads, and nothing is collected meanwhile. Whoever includes this file says in `flags` how the compiler has to report.
///
/// Where memory was read by both, nobody sees that they have made something else of it. So what the function gives back is compared with the answer as well, and an exception
/// is no answer. It still does not see that a value was asked too loosely as long as both give the same: whoever has read whether a number is 0 has read the number.
#include <elf.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>

enum { CHECKER_REST, CHECKER_COMPARES, CHECKER_RUNS };
static int checker_phase;
#ifdef LOKMA_JIT
#define T2_IS_BUILT (checker_phase == CHECKER_REST)
#endif
#include "harness.h"
#define CHECKER_QUIET __attribute__((no_sanitize("coverage", "address")))

typedef enum CheckerWhat { CHECKER_FIXED, CHECKER_OBJECT, CHECKER_VALUES, CHECKER_ITEMS, CHECKER_SHAPE, CHECKER_REF, CHECKER_ENTRIES, CHECKER_TEXT, CHECKER_CONTEXT, CHECKER_RUNTIME, CHECKER_TABLE, CHECKER_COUNT } CheckerWhat;

/// Variables lie on the stack and not in memory of the sanitizer, so that an address says whose they are.
const char *__asan_default_options(void) { return "detect_stack_use_after_return=0"; }

/// Memory that was there before the call. `of` is whom it belongs to.
typedef struct CheckerArea {
    uintptr_t from, to;
    const void *of;
    CheckerWhat what;
} CheckerArea;

/// Eight bytes: which of them the comparison has read, and which the function has written, or read before it wrote them itself. Each place that reads them is kept, because one
/// may read a flag that no answer rests on and the next one another flag beside it.
enum { CHECKER_READERS = 6 };
typedef struct CheckerSeen {
    uintptr_t at;
    void *readers[CHECKER_READERS], *writer;
    uint8_t reader_count, bits[CHECKER_READERS];
    uint8_t compared, writes;
} CheckerSeen;

typedef struct CheckerFunction {
    uintptr_t from, is_entry;
} CheckerFunction;

typedef struct CheckerFinding {
    char text[400];
} CheckerFinding;

enum { CHECKER_SEEN = 1 << 16, CHECKER_FINDINGS = 64 };
static CheckerSeen checker_seen[CHECKER_SEEN];
static uint32_t checker_used[CHECKER_SEEN];
static int checker_used_count;
static CheckerArea *checker_areas, *checker_owns;
static int checker_area_count, checker_area_room, checker_own_count, checker_own_room;
static CheckerFunction *checker_functions;
static size_t checker_function_count;
static CheckerFinding checker_findings[CHECKER_FINDINGS];
/// How many findings there were, how many answers were looked at, and how many reads found no room.
static int checker_found, checker_kept, checker_checks, checker_lost;
/// Something was left out on purpose, so what is found is only counted.
static bool checker_is_planted;
/// Somebody else is told when the layout of a prototype changes, so an answer need not compare it.
static bool checker_trusts_prototypes;
/// If this is set the answer has to ask for class and flags itself, but for the class of an object that it knows as the very same one. An answer of the JIT rests on objects that it has met
/// before and that keep both.
static bool (*checker_knows)(const JSObject *p);
static uintptr_t checker_frame;

CHECKER_QUIET static void checker_note(uintptr_t at, size_t size, bool writes, void *pc)
{
    if (likely(checker_phase == CHECKER_REST))
        return;
    while (size > 0) {
        uintptr_t eight = at & ~(uintptr_t)7;
        size_t from = at & 7, count = size < 8 - from ? size : 8 - from;
        uint8_t bits = (uint8_t)(((1u << count) - 1) << from);
        uint32_t i = (uint32_t)(eight * 0x9E3779B97F4A7C15ull >> 48);
        CheckerSeen *seen = NULL;
        for (int far = 0; far < 512 && !seen; far++, i = (i + 1) % CHECKER_SEEN)
            if (!checker_seen[i].at || checker_seen[i].at == eight)
                seen = &checker_seen[i];
        if (!seen) {
            checker_lost++;
        } else {
            if (!seen->at)
                checker_used[checker_used_count++] = (uint32_t)(seen - checker_seen);
            seen->at = eight;
            if (checker_phase == CHECKER_COMPARES) {
                if (!writes)
                    seen->compared |= bits;
            } else if (writes) {
                if (!seen->writes)
                    seen->writer = pc;
                seen->writes |= bits;
            } else {
                int k = 0;
                while (k < seen->reader_count && seen->readers[k] != pc)
                    k++;
                if (k == seen->reader_count && k < CHECKER_READERS - 1)
                    seen->reader_count++;
                k = k < CHECKER_READERS ? k : CHECKER_READERS - 1;
                seen->readers[k] = pc;
                seen->bits[k] |= bits & ~seen->writes;
            }
        }
        at += count;
        size -= count;
    }
}

#define CHECKER_REPORTS(size)                                                                                                                                  \
    CHECKER_QUIET void __sanitizer_cov_load##size(void *at) { checker_note((uintptr_t)at, size, false, __builtin_return_address(0)); } \
    CHECKER_QUIET void __sanitizer_cov_store##size(void *at) { checker_note((uintptr_t)at, size, true, __builtin_return_address(0)); }
CHECKER_REPORTS(1)
CHECKER_REPORTS(2)
CHECKER_REPORTS(4)
CHECKER_REPORTS(8)
CHECKER_REPORTS(16)
CHECKER_QUIET void __sanitizer_cov_trace_pc_guard(uint32_t *guard) { (void)guard; }
CHECKER_QUIET void __sanitizer_cov_trace_pc_guard_init(uint32_t *from, uint32_t *to) { (void)from, (void)to; }
CHECKER_QUIET void __sanitizer_cov_pcs_init(const uintptr_t *from, const uintptr_t *to)
{
    checker_functions = (CheckerFunction *)(uintptr_t)from;
    checker_function_count = (to - from) / 2;
}

/// A value that is copied as a whole is reported by the address sanitizer, not by the other one.
extern void *__real___asan_memcpy(void *to, const void *from, size_t size);
extern void *__real___asan_memmove(void *to, const void *from, size_t size);
extern void *__real___asan_memset(void *to, int byte, size_t size);
extern int __real_memcmp(const void *a, const void *b, size_t size);
CHECKER_QUIET void *__wrap___asan_memcpy(void *to, const void *from, size_t size)
{
    checker_note((uintptr_t)from, size, false, __builtin_return_address(0));
    checker_note((uintptr_t)to, size, true, __builtin_return_address(0));
    return __real___asan_memcpy(to, from, size);
}
CHECKER_QUIET void *__wrap___asan_memmove(void *to, const void *from, size_t size)
{
    checker_note((uintptr_t)from, size, false, __builtin_return_address(0));
    checker_note((uintptr_t)to, size, true, __builtin_return_address(0));
    return __real___asan_memmove(to, from, size);
}
CHECKER_QUIET void *__wrap___asan_memset(void *to, int byte, size_t size)
{
    checker_note((uintptr_t)to, size, true, __builtin_return_address(0));
    return __real___asan_memset(to, byte, size);
}
CHECKER_QUIET int __wrap_memcmp(const void *a, const void *b, size_t size)
{
    checker_note((uintptr_t)a, size, false, __builtin_return_address(0));
    checker_note((uintptr_t)b, size, false, __builtin_return_address(0));
    return __real_memcmp(a, b, size);
}

static CHECKER_QUIET void checker_add(CheckerArea **list, int *count, int *room, CheckerArea area)
{
    if (*count == *room) {
        *room = *room * 2 + 4096;
        *list = realloc(*list, *room * sizeof(CheckerArea));
    }
    (*list)[(*count)++] = area;
}

/// The engine asks the system for each block when it is built with the address sanitizer. What the call gets itself is nobody else's.
static JSMallocFunctions checker_system;
static CHECKER_QUIET void checker_own(void *block, size_t size)
{
    if (checker_phase == CHECKER_RUNS && block)
        checker_add(&checker_owns, &checker_own_count, &checker_own_room, (CheckerArea){ (uintptr_t)block, (uintptr_t)block + size, NULL, CHECKER_FIXED });
}
static CHECKER_QUIET void *checker_calloc(void *opaque, size_t count, size_t size)
{
    void *block = checker_system.js_calloc(opaque, count, size);
    checker_own(block, count * size);
    return block;
}
static CHECKER_QUIET void *checker_malloc(void *opaque, size_t size)
{
    void *block = checker_system.js_malloc(opaque, size);
    checker_own(block, size);
    return block;
}
static CHECKER_QUIET void *checker_realloc(void *opaque, void *old, size_t size)
{
    void *block = checker_system.js_realloc(opaque, old, size);
    checker_own(block, size);
    return block;
}
/// Has to be called before the first answer is made.
static void checker_begin(void)
{
    if (rt->mf.js_malloc == checker_malloc)
        return;
    checker_system = rt->mf;
    rt->mf.js_calloc = checker_calloc;
    rt->mf.js_malloc = checker_malloc;
    rt->mf.js_realloc = checker_realloc;
}

static void checker_area(const void *from, size_t size, const void *of, CheckerWhat what)
{
    if (from && size)
        checker_add(&checker_areas, &checker_area_count, &checker_area_room, (CheckerArea){ (uintptr_t)from, (uintptr_t)from + size, of, what });
}
/// How often something is held stands in front of it. That and the marks of the collector beside it decide nothing that a script sees.
static void checker_counted(const void *p) { checker_area(js_rc((void *)p), (const char *)p - (const char *)js_rc((void *)p), p, CHECKER_COUNT); }

/// A text that somebody holds never changes. That of an argument is another one the next time, and no answer holds it.
static void checker_value(JSValueConst v, CheckerWhat what)
{
    int tag = JS_VALUE_GET_TAG(v);

    if (tag == JS_TAG_STRING || tag == JS_TAG_SYMBOL) {
        JSString *p = JS_VALUE_GET_STRING(v);
        checker_counted(p);
        checker_area(p, sizeof(*p), p, CHECKER_FIXED);
        if (p->kind != JS_STRING_KIND_NORMAL)
            checker_area(p + 1, sizeof(JSStringSlice), p, CHECKER_FIXED);
        checker_area(strv(p), ((size_t)p->len + !p->is_wide_char) << p->is_wide_char, p, tag == JS_TAG_SYMBOL ? CHECKER_FIXED : what);
    } else if (tag == JS_TAG_STRING_ROPE) {
        checker_area(JS_VALUE_GET_PTR(v), sizeof(JSStringRope), NULL, what);
        checker_value(JS_VALUE_GET_STRING_ROPE(v)->left, what);
        checker_value(JS_VALUE_GET_STRING_ROPE(v)->right, what);
    } else if (tag == JS_TAG_BIG_INT) {
        const JSBigInt *p = JS_VALUE_GET_PTR(v);
        checker_area(p, sizeof(*p) + p->len * sizeof(p->tab[0]), p, what);
    }
}

/// The members of a set. How they hang together, which places are empty, and how many stand on one of them says nothing that their number and their values do not say.
static void checker_members(const JSObject *p)
{
    struct list_head *el;

    checker_area(&p->u.map_state->records, sizeof(struct list_head), p, CHECKER_COUNT);
    list_for_each(el, &p->u.map_state->records) {
        const JSMapRecord *record = list_entry(el, JSMapRecord, link);
        checker_area(record, offsetof(JSMapRecord, key), p, CHECKER_COUNT);
        checker_area(&record->key, sizeof(JSValue), p, CHECKER_ENTRIES);
        checker_value(WriteBarrier_get(&record->key), CHECKER_FIXED);
    }
}
static void checker_object(const JSObject *p)
{
    const JSShapeProperty *names = get_shape_prop(p->shape);

    checker_counted(p);
    checker_area(p, sizeof(*p), p, CHECKER_OBJECT);
    checker_area(p->prop, p->shape->prop_count * sizeof(JSProperty), p, CHECKER_VALUES);
    for (int i = 0; p->prop && i < p->shape->prop_count; i++)
        if (!(names[i].flags & JS_PROP_TMASK) && names[i].atom != JS_ATOM_NULL)
            checker_value(p->prop[i].u.value, CHECKER_FIXED);
        else if ((names[i].flags & JS_PROP_TMASK) == JS_PROP_VARREF)
            checker_value(*p->prop[i].u.var_ref->pvalue, CHECKER_FIXED);
    if (p->class_id == JS_CLASS_BYTECODE_FUNCTION && p->u.func.function_bytecode && p->u.func.var_refs)
        checker_area(p->u.func.var_refs, p->u.func.function_bytecode->closure_var_count * sizeof(JSVarRef *), p, CHECKER_FIXED);
    for (int i = 0; p->class_id == JS_CLASS_BYTECODE_FUNCTION && p->u.func.function_bytecode && p->u.func.var_refs && i < p->u.func.function_bytecode->closure_var_count; i++)
        if (p->u.func.var_refs[i])
            checker_counted(p->u.func.var_refs[i]);
    if (p->class_id == JS_CLASS_ARRAY && p->fast_array) {
        checker_area(p->u.array.u.values, p->u.array.count * sizeof(JSValue), p, CHECKER_ITEMS);
        for (uint32_t i = 0; i < p->u.array.count; i++)
            checker_value(p->u.array.u.values[i], CHECKER_FIXED);
    }
    if (p->class_id >= JS_CLASS_MAP && p->class_id <= JS_CLASS_WEAKSET && p->u.map_state)
        checker_area(p->u.map_state, sizeof(JSMapState), p, CHECKER_ENTRIES);
    if (p->class_id == JS_CLASS_SET && p->u.map_state)
        checker_members(p);
}

static void checker_bytecode(const JSFunctionBytecode *b)
{
    checker_counted(b);
    checker_area(b, sizeof(*b), b, CHECKER_FIXED);
    checker_area(b->byte_code_buf, b->byte_code_len, b, CHECKER_FIXED);
    checker_area(b->vardefs, (b->arg_count + b->var_count) * sizeof(JSVarDef), b, CHECKER_FIXED);
    checker_area(b->closure_var, b->closure_var_count * sizeof(JSClosureVar), b, CHECKER_FIXED);
    checker_area(b->cpool, b->cpool_count * sizeof(JSValue), b, CHECKER_FIXED);
    for (int i = 0; i < b->cpool_count; i++)
        checker_value(b->cpool[i], CHECKER_FIXED);
}

static int checker_compare(const void *a, const void *b)
{
    const CheckerArea *x = a, *y = b;
    return x->from != y->from ? (x->from < y->from ? -1 : 1) : (x->what == CHECKER_TEXT) - (y->what == CHECKER_TEXT);
}

/// Writes down everything that is there, and forgets what the last check has seen.
static void checker_look_around(JSContext *ctx, JSValueConst this_obj, int argc, JSValueConst *argv)
{
    JSRuntime *rt = ctx->rt;
    struct list_head *el;

    checker_area_count = checker_own_count = 0;
    for (int i = 0; i < checker_used_count; i++)
        checker_seen[checker_used[i]] = (CheckerSeen){ 0 };
    checker_used_count = 0;
    checker_area(rt->class_array, rt->class_count * sizeof(JSClass), NULL, CHECKER_FIXED);
    checker_area(rt->atom_array, rt->atom_size * sizeof(void *), NULL, CHECKER_FIXED);
    checker_area(rt->atom_hash, rt->atom_hash_size * sizeof(uint32_t), NULL, CHECKER_FIXED);
    checker_area(rt->shape_hash, rt->shape_hash_size * sizeof(JSShape *), NULL, CHECKER_TABLE);
    for (int i = 0; i < rt->atom_size; i++)
        if (!atom_is_free(rt->atom_array[i]))
            checker_value(JS_MKPTR(JS_TAG_STRING, rt->atom_array[i]), CHECKER_FIXED);
    list_for_each(el, &rt->context_list)
        checker_area(list_entry(el, JSContext, link)->class_proto, rt->class_count * sizeof(JSValue), NULL, CHECKER_FIXED);
    list_for_each(el, &rt->gc_obj_list) {
        const JSGCObjectHeader *gp = list_entry(el, JSGCObjectHeader, link);
        switch (JS_GC_TYPE(gp)) {
        case JS_GC_OBJ_TYPE_JS_OBJECT: checker_object((const JSObject *)gp); break;
        case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE: checker_bytecode((const JSFunctionBytecode *)gp); break;
        case JS_GC_OBJ_TYPE_SHAPE: {
            const JSShape *sh = (const JSShape *)gp;
            checker_counted(sh);
            checker_area(sh, (const char *)(get_shape_prop((JSShape *)gp) + sh->prop_size) - (const char *)sh, sh, CHECKER_SHAPE);
            break;
        }
        case JS_GC_OBJ_TYPE_VAR_REF:
            checker_counted(gp);
            checker_area(gp, sizeof(JSVarRef), gp, CHECKER_REF);
            checker_value(*((const JSVarRef *)gp)->pvalue, CHECKER_FIXED);
            break;
        default: break;
        }
    }
    checker_area(ctx, sizeof(*ctx), ctx, CHECKER_CONTEXT);
    checker_area(rt, sizeof(*rt), rt, CHECKER_RUNTIME);
#ifdef LOKMA_SHARES_NAMES
    if (rt->shared_names) {
        const JSString *last = rt->shared_names->str[JS_ATOM_END - 1];
        checker_area(rt->shared_names, (const char *)last + js_own_name_size(last->len) - (const char *)rt->shared_names, NULL, CHECKER_FIXED);
    }
#endif
    checker_value(this_obj, CHECKER_TEXT);
    for (int i = 0; i < argc; i++)
        checker_value(argv[i], CHECKER_TEXT);
    qsort(checker_areas, checker_area_count, sizeof(CheckerArea), checker_compare);
}

#define CHECKER_IS_AT(type, field) (off >= offsetof(type, field) && off < offsetof(type, field) + sizeof(((type *)0)->field))
/// Whether the comparison has read a byte.
static bool checker_was_compared(uintptr_t at)
{
    for (int i = 0; i < checker_used_count; i++)
        if (checker_seen[checker_used[i]].at == (at & ~(uintptr_t)7))
            return checker_seen[checker_used[i]].compared >> (at & 7) & 1;
    return false;
}
/// Where the flags of a realm lie that say whether lists are what they were at the start.
static uintptr_t checker_list_flags(const JSContext *ctx)
{
    static const union {
        JSContext context;
        uint8_t bytes[sizeof(JSContext)];
    } asked = { .context = { .std_array_iterator = 1 } };
    size_t i = 0;
    while (!asked.bytes[i])
        i++;
    return (uintptr_t)ctx + i;
}
/// How something that `list.entries()` gives is walked: js_check_std_array_iterator() hears of each change to these names in these prototypes, of `Array.prototype` only the first one, or to what is above them, and lets
/// a flag fall. Only for
/// an answer that has asked for this flag. `Object.prototype` is none of them, although the flag hears of it too: everything that is looked for ends there, and an answer has to ask for it.
static bool checker_asks_walking(JSContext *ctx, const CheckerArea *a, size_t off)
{
    static const int classes[] = { JS_CLASS_ARRAY, JS_CLASS_ARRAY_ITERATOR, JS_CLASS_ITERATOR };
    static const JSAtom names[] = { JS_ATOM_Symbol_iterator, JS_ATOM_next, JS_ATOM_return };

    if (!checker_was_compared(checker_list_flags(ctx)))
        return false;
    if (a->what == CHECKER_CONTEXT && CHECKER_IS_AT(JSContext, array_iterator_next))
        return true;
    if (a->what != CHECKER_OBJECT && a->what != CHECKER_VALUES)
        return false;
    for (size_t i = 0; i < countof(classes); i++) {
        JSObject *p = JS_VALUE_GET_OBJ(ctx->class_proto[classes[i]]);
        if (a->of == p && a->what == CHECKER_OBJECT && off >= sizeof(JSGCObjectHeader) && off < offsetof(JSObject, prop))
            return true;
        for (size_t k = 0; k < (i ? countof(names) : 1); k++) {
            JSProperty *pr;
            JSShapeProperty *prs = find_own_property(&pr, p, names[k]);
            if (!prs || (prs->flags & JS_PROP_TMASK))
                continue;
            if (a->what == CHECKER_VALUES ? a->of == p && off / sizeof(JSProperty) == (size_t)(pr - p->prop) : JS_VALUE_GET_TAG(pr->u.value) == JS_TAG_OBJECT && a->of == JS_VALUE_GET_OBJ(pr->u.value) && CHECKER_IS_AT(JSObject, class_id))
                return true;
        }
    }
    return false;
}

/// The area that an address lies in. One text can stand there several times, and as that of an argument it counts as one: it is the last of them (checker_compare()).
static const CheckerArea *checker_find(uintptr_t at)
{
    const CheckerArea *found = NULL;
    int low = 0, high = checker_area_count;

    while (low < high) {
        int middle = (low + high) / 2;
        if (checker_areas[middle].from <= at)
            low = middle + 1;
        else
            high = middle;
    }
    for (int i = low - 1, far = 0; i >= 0 && far < 64; i--, far++)
        if (at < checker_areas[i].to && (!found || checker_areas[i].what == CHECKER_TEXT))
            found = &checker_areas[i];
    return found;
}

static bool checker_is_own(uintptr_t at)
{
    for (int i = checker_own_count - 1; i >= 0; i--)
        if (at >= checker_owns[i].from && at < checker_owns[i].to)
            return true;
    return false;
}

/// Whether a layout was compared by what is in it and not by its address: then only what was read of it was asked.
static bool checker_is_opened(const JSShape *shape)
{
    uintptr_t eight = (uintptr_t)&shape->proto;
    for (int i = 0; i < checker_used_count; i++)
        if (checker_seen[checker_used[i]].at == eight)
            return checker_seen[checker_used[i]].compared != 0;
    return false;
}

/// How a new object finds its layout: the table of all layouts, the links between them and the guesses about their room. A plan has the layout itself, and
/// what the function has found is compared with it.
static bool checker_finds_layout(const CheckerArea *a, size_t off)
{
    switch (a->what) {
    case CHECKER_TABLE: case CHECKER_COUNT: return true;
    case CHECKER_SHAPE: return CHECKER_IS_AT(JSShape, shape_hash_next) || CHECKER_IS_AT(JSShape, next_shape) || CHECKER_IS_AT(JSShape, births);
    case CHECKER_RUNTIME:
        return CHECKER_IS_AT(JSRuntime, hash_key) || CHECKER_IS_AT(JSRuntime, prop_hash_seed) || CHECKER_IS_AT(JSRuntime, shape_hash_mul) || CHECKER_IS_AT(JSRuntime, shape_hash_bits) || CHECKER_IS_AT(JSRuntime, shape_hash_size)
            || CHECKER_IS_AT(JSRuntime, shape_hash_count) || CHECKER_IS_AT(JSRuntime, shape_hash) || CHECKER_IS_AT(JSRuntime, shape_history) || CHECKER_IS_AT(JSRuntime, kept_shape_index) || CHECKER_IS_AT(JSRuntime, seen_coin)
            || CHECKER_IS_AT(JSRuntime, keeps_shapes) || CHECKER_IS_AT(JSRuntime, copied_shapes) || CHECKER_IS_AT(JSRuntime, learns_step) || CHECKER_IS_AT(JSRuntime, forgotten) || CHECKER_IS_AT(JSRuntime, forgets);
    default: return false;
    }
}

/// The layout that every regular expression is born with. Its realm holds it, so nobody changes it in place.
static bool checker_is_of_expressions(const JSShape *shape)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list)
        if (list_entry(el, JSContext, link)->regexp_shape == shape)
            return true;
    return false;
}

/// What never changes as long as its owner lives, and what lies behind an address that is asked for itself: a layout is only found through an object,
/// whose word for it is looked at. A list that keeps its elements as properties counts none of them (convert_fast_array_to_array), and `fast_array` is asked with its class.
static bool checker_is_fixed(const CheckerArea *a, size_t off)
{
    if (checker_finds_layout(a, off))
        return true;
    switch (a->what) {
    case CHECKER_FIXED: return true;
    case CHECKER_SHAPE: return CHECKER_IS_AT(JSShape, header) || !checker_is_opened(a->of) || checker_is_of_expressions(a->of);
    case CHECKER_OBJECT: {
        const JSObject *p = a->of;
        bool is_function = p->class_id == JS_CLASS_BYTECODE_FUNCTION || p->class_id == JS_CLASS_C_FUNCTION;
        return CHECKER_IS_AT(JSObject, header) || ((!checker_knows || checker_knows(p)) && CHECKER_IS_AT(JSObject, class_id)) || CHECKER_IS_AT(JSObject, prop) || (is_function && off >= offsetof(JSObject, u))
            || (checker_trusts_prototypes && p->is_prototype && CHECKER_IS_AT(JSObject, shape))
            || (p->class_id == JS_CLASS_ARRAY && !p->fast_array && CHECKER_IS_AT(JSObject, u.array.count));
    }
    case CHECKER_REF: return off < offsetof(JSVarRef, pvalue);
    case CHECKER_CONTEXT:
        return CHECKER_IS_AT(JSContext, rt) || CHECKER_IS_AT(JSContext, class_proto) || CHECKER_IS_AT(JSContext, array_ctor) || CHECKER_IS_AT(JSContext, regexp_shape) || CHECKER_IS_AT(JSContext, object_shape) || CHECKER_IS_AT(JSContext, array_shape) || CHECKER_IS_AT(JSContext, function_shape) || CHECKER_IS_AT(JSContext, global_obj) || CHECKER_IS_AT(JSContext, global_var_obj)
            || CHECKER_IS_AT(JSContext, interrupt_counter);
    case CHECKER_RUNTIME:
#ifdef LOKMA_SHARES_NAMES
        if (CHECKER_IS_AT(JSRuntime, shared_names))
            return true;
#endif
        return CHECKER_IS_AT(JSRuntime, class_array) || CHECKER_IS_AT(JSRuntime, class_count) || CHECKER_IS_AT(JSRuntime, atom_array) || CHECKER_IS_AT(JSRuntime, atom_size)
            || CHECKER_IS_AT(JSRuntime, atom_hash) || CHECKER_IS_AT(JSRuntime, atom_hash_size) || CHECKER_IS_AT(JSRuntime, current_stack_frame) || CHECKER_IS_AT(JSRuntime, stack_limit) || CHECKER_IS_AT(JSRuntime, steps_done);
    default: return false;
    }
}

static const char *checker_field(JSContext *ctx, const CheckerArea *a, size_t off, char *room, size_t size)
{
    static const char *const names[] = { "fixed", "object", "value of", "element", "layout", "captured variable", "entries", "text of an argument", "context", "runtime", "table of layouts", "count" };
    char name[64] = "";

    if (a->what == CHECKER_VALUES)
        JS_AtomGetStrRT(ctx->rt, name, sizeof(name), get_shape_prop(((const JSObject *)a->of)->shape)[off / sizeof(JSProperty)].atom);
    snprintf(room, size, "%s %s+%zu", names[a->what], name, a->what == CHECKER_VALUES ? off % sizeof(JSProperty) : off);
    return room;
}

/// The start of the function that an address of the program belongs to.
static uintptr_t checker_function_of(uintptr_t pc)
{
    uintptr_t best = 0;
    for (size_t i = 0; i < checker_function_count; i++)
        if (checker_functions[i].is_entry & 1 && checker_functions[i].from <= pc && checker_functions[i].from > best)
            best = checker_functions[i].from;
    return best;
}

/// The name that stands for an address in the program's own list of names. No other program is asked, because a test may not start any.
static const char *checker_name_of(uintptr_t at)
{
    extern char __executable_start[];
    static char *file;
    static uintptr_t base;

    if (!file) {
        FILE *self = fopen("/proc/self/exe", "rb");
        long size = self && !fseek(self, 0, SEEK_END) ? ftell(self) : 0;
        file = calloc(1, size + 1);
        if (!size || fseek(self, 0, SEEK_SET) || fread(file, 1, size, self) != (size_t)size)
            abort();
        fclose(self);
        base = ((Elf64_Ehdr *)file)->e_type == ET_DYN ? (uintptr_t)__executable_start : 0;
    }
    const Elf64_Ehdr *head = (const Elf64_Ehdr *)file;
    const Elf64_Shdr *parts = (const Elf64_Shdr *)(file + head->e_shoff);
    for (int i = 0; i < head->e_shnum; i++) {
        if (parts[i].sh_type != SHT_SYMTAB)
            continue;
        const Elf64_Sym *names = (const Elf64_Sym *)(file + parts[i].sh_offset);
        for (size_t k = 0; k < parts[i].sh_size / sizeof(Elf64_Sym); k++)
            if (names[k].st_value && at >= base + names[k].st_value && at < base + names[k].st_value + (names[k].st_size ? names[k].st_size : 1))
                return file + parts[parts[i].sh_link].sh_offset + names[k].st_name;
    }
    return "?";
}

/// The flags of an object lie in one word, and only some of them stay what they are. These functions want one of those: whether it is a proxy or answers for
/// its names itself, whether it can be called, and whether it is the one that looks like nothing.
static bool checker_asks_kind(const CheckerArea *a, size_t off, uintptr_t pc)
{
    static const void *const asking[] = { JS_CallInternal, JS_Call, JS_IsFunction, JS_HasProperty, JS_GetPrototype, JS_GetPropertyInternal, JS_GetOwnPropertyInternal2, JS_ToBoolFree, JS_IsHTMLDDA, js_is_array,
        js_object_hasOwnProperty, js_operator_typeof };
    uintptr_t function = checker_function_of(pc);

    for (size_t i = 0; !checker_knows && a->what == CHECKER_OBJECT && off >= sizeof(JSGCObjectHeader) && off < offsetof(JSObject, class_id) && i < countof(asking); i++)
        if ((uintptr_t)asking[i] == function)
            return true;
    return false;
}

/// Whether lists are filled in the usual way, asked by those who add an element: JSRuntime.surroundings counts when it changes. The flag beside it says how lists are walked, and that is asked.
static bool checker_asks_filling(const CheckerArea *a, size_t off, uintptr_t pc)
{
    const uintptr_t function = checker_function_of(pc);
    return checker_knows && a->what == CHECKER_CONTEXT && off < offsetof(JSContext, array_shape) && (function == (uintptr_t)JS_SetPropertyValue || function == (uintptr_t)js_array_push || function == (uintptr_t)JS_CallInternal);
}

/// The notes of a debug build about the handler for interrupts (js_ask_host). Only assertions look at them.
static bool checker_notes_host(const CheckerArea *a, size_t off)
{
#ifndef NDEBUG
    return a->what == CHECKER_RUNTIME && (CHECKER_IS_AT(JSRuntime, host_is_asked) || CHECKER_IS_AT(JSRuntime, host_has_changed));
#else
    return false;
#endif
}

/// What a call writes and takes back or what only counts calls: the frame that runs, and the counters that say when to ask whether to stop.
static bool checker_is_no_effect(const CheckerArea *a, size_t off)
{
    return checker_finds_layout(a, off) || (a->what == CHECKER_RUNTIME && (CHECKER_IS_AT(JSRuntime, current_stack_frame) || CHECKER_IS_AT(JSRuntime, steps_done))) || (a->what == CHECKER_CONTEXT && CHECKER_IS_AT(JSContext, interrupt_counter));
}

/// Functions whose reads and writes decide nothing that a script sees: they count references, find memory and let go of it.
static bool checker_keeps_house(uintptr_t pc)
{
    static const void *const house[] = {
        js_malloc_rt, js_calloc_rt, js_malloc_slow, js_free_rt, js_realloc_rt, js_arena_malloc, js_arena_calloc, js_arena_free, js_arena_realloc, js_trigger_gc,
        JS_FreeValueRT, js_free_value_rt, js_dup, free_zero_refcount, arena_malloc_large, js_arena_usable_size, list_add_tail, __list_add, list_del, list_add, list_empty, js_free_value_slow, js_free_first, js_count_growth, arena_calloc_large, js_new_shape_nohash, js_open_var_ref,
#ifdef LOKMA_PLANS
        p_asks, p_answer, p_open_plans, p_begin, p_pause, p_has_room,
#endif
#ifdef LOKMA_JIT
        t2_copies_whole, t2_learn_copy,
#if J2_IS_BUILT && defined(J2_ASKS)
        j2_ask_freed,
#endif
#endif
    };
    uintptr_t function = checker_function_of(pc);
    for (size_t i = 0; i < countof(house); i++)
        if ((uintptr_t)house[i] == function)
            return true;
    return false;
}

/// Counts what was found, and keeps each kind of it once, unless `checker_is_planted`.
static void checker_report(const char *format, ...)
{
    char text[sizeof(checker_findings[0].text)];
    va_list words;

    checker_found++;
    if (checker_is_planted)
        return;
    va_start(words, format);
    vsnprintf(text, sizeof(text), format, words);
    va_end(words);
    for (int i = 0; i < checker_kept; i++)
        if (!strcmp(checker_findings[i].text, text))
            return;
    if (checker_kept < CHECKER_FINDINGS)
        strcpy(checker_findings[checker_kept++].text, text);
}

/// Says what the function has touched and the comparison has not. Which lists are being joined is written and taken back by the same call.
static void checker_judge(JSContext *ctx, const JSFunctionBytecode *b)
{
    extern char __executable_start[], _end[], __data_start[];
    char room[160], name[64];

    JS_AtomGetStrRT(ctx->rt, name, sizeof(name), b->func_name);
    for (int i = 0; i < checker_used_count; i++) {
        const CheckerSeen *seen = &checker_seen[checker_used[i]];
        for (int reader = 0; reader <= seen->reader_count; reader++) {
            const bool writes = reader == seen->reader_count;
            int bits = writes ? seen->writes : seen->bits[reader] & ~seen->compared;
            void *pc = writes ? seen->writer : seen->readers[reader];
            if (!bits)
                continue;
            uintptr_t at = seen->at + __builtin_ctz(bits);
            const CheckerArea *a = checker_find(at);
            if (checker_is_own(at) || checker_keeps_house((uintptr_t)pc - 1))
                continue;
            if (writes && at - (uintptr_t)&js_joins < sizeof(js_joins))
                continue;
            if (a && (checker_notes_host(a, at - a->from) || (writes ? checker_is_no_effect(a, at - a->from) : checker_asks_walking(ctx, a, at - a->from) || checker_is_fixed(a, at - a->from) || checker_asks_kind(a, at - a->from, (uintptr_t)pc - 1) || checker_asks_filling(a, at - a->from, (uintptr_t)pc - 1))))
                continue;
            if (a)
                checker_field(ctx, a, at - a->from, room, sizeof(room));
            else if (at >= (uintptr_t)__executable_start && at < (uintptr_t)_end) {
                if (at < (uintptr_t)__data_start || at - (uintptr_t)&checker_phase < sizeof(checker_phase))
                    continue;
                snprintf(room, sizeof(room), "static %s", checker_name_of(at));
            } else if (at < checker_frame && at > checker_frame - (64 << 20))
                continue;
            else if (at >= checker_frame && at < checker_frame + (64 << 20))
                snprintf(room, sizeof(room), "the frame of a caller");
            else
                snprintf(room, sizeof(room), "something unknown");
            checker_report("%s %s %s, in %s", name, writes ? "WRITES" : "reads", room, checker_name_of((uintptr_t)pc - 1));
        }
    }
}

/// Two texts that say the same are one, as for a script. A plan can give something new, and that is compared as on probation.
static bool checker_is_same(JSContext *ctx, JSValueConst a, JSValueConst b)
{
#ifdef LOKMA_PLANS
    return p_is_alike(ctx, a, b);
#endif
    if (!JS_IsString(a) || !JS_IsString(b))
        return js_same_value(ctx, a, b);
    JSValue x = JS_ToString(ctx, a), y = JS_ToString(ctx, b);
    bool is_same = !js_string_compare(JS_VALUE_GET_STRING(x), JS_VALUE_GET_STRING(y));
    JS_FreeValue(ctx, x);
    JS_FreeValue(ctx, y);
    return is_same;
}

/// Runs `compares`, which asks whether an answer holds as a program does, and then the function, which has to give `given`. Says how many findings there were.
static CHECKER_QUIET int checker_run(JSContext *ctx, JSObject *f, JSValueConst this_obj, int argc, const JSValue *argv, bool (*compares)(const void *answer, int argc, const JSValue *argv), const void *answer, JSValueConst given)
{
    JSRuntime *rt = ctx->rt;
    size_t threshold = rt->malloc_gc_threshold;
    int before = checker_found, counter = ctx->interrupt_counter;

    checker_checks++;
    checker_look_around(ctx, this_obj, argc, (JSValueConst *)argv);
    checker_frame = (uintptr_t)__builtin_frame_address(0);
    checker_phase = CHECKER_COMPARES;
    bool holds = compares(answer, argc, argv);
    checker_phase = CHECKER_REST;
    rt->malloc_gc_threshold = SIZE_MAX;
    ctx->interrupt_counter = INT32_MAX;
    checker_phase = CHECKER_RUNS;
    JSValue real = JS_CallInternal(ctx, JS_MKPTR(JS_TAG_OBJECT, f), this_obj, JS_UNDEFINED, argc, (JSValueConst *)argv, JS_CALL_FLAG_COPY_ARGV);
    checker_phase = CHECKER_REST;
    rt->malloc_gc_threshold = threshold;
    ctx->interrupt_counter = counter;
    checker_judge(ctx, f->u.func.function_bytecode);
    if (!holds)
        checker_report("an answer that was just made does not hold");
    if (JS_IsException(real)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        checker_report("an answer where the function throws");
    } else if (!checker_is_same(ctx, real, given)) {
        checker_report("an answer that is not that of the function");
    }
    JS_FreeValue(ctx, real);
    return checker_found - before;
}

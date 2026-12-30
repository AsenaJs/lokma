/// The checker of the tests (tests/checker.h) in a whole program that is built with LOKMA_CHECKED: each plan and each remembered answer is compared once when it is made, then
/// its function runs in the interpreter, and whatever that reads beside the comparison ends the process with a line that says what was forgotten. So does a plan that says
/// something else than its function. Off the test machine nobody wants this build.
///
/// It differs from that of the tests in four things. There is one check at a time, whatever the number of threads; who comes meanwhile is not checked and counted. The heap
/// is walked after the function has run, and only for the addresses that nobody can place otherwise. A process spends a quarter of its time on it at most. And without the
/// address sanitizer nobody reports values that are copied as a whole, so the plan says itself which ones it has read.
///
/// LOKMA_CHECKED_PLANT=1 forgets the passports of the first plans, and the process has to end. A process adds lines to LOKMA_CHECKED_LOG, or to
/// /tmp/lokma-checked.log if that file is there: a silence says nothing before one has seen how much was looked at.
#include <elf.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <sys/auxv.h>
#include <unistd.h>
#define CHECKED_QUIET __attribute__((no_sanitize("coverage")))

typedef enum CheckedWhat { CHECKED_FIXED, CHECKED_OBJECT, CHECKED_VALUES, CHECKED_ITEMS, CHECKED_SHAPE, CHECKED_REF, CHECKED_ENTRIES, CHECKED_TEXT, CHECKED_CONTEXT, CHECKED_RUNTIME, CHECKED_TABLE, CHECKED_COUNT } CheckedWhat;

/// Memory that was there before the call. `of` is whom it belongs to.
typedef struct CheckedArea {
    uintptr_t from, to;
    const void *of;
    CheckedWhat what;
} CheckedArea;

/// Eight bytes: which of them the comparison has read, and which the function has read before it wrote them itself, or written.
enum { CHECKED_READERS = 6 };
typedef struct CheckedSeen {
    uintptr_t at;
    void *readers[CHECKED_READERS], *writer;
    uint8_t reader_count, bits[CHECKED_READERS];
    uint8_t compared, writes;
} CheckedSeen;

/// An address that somebody has to explain, and what was found there.
typedef struct CheckedQuestion {
    uintptr_t at;
    const void *of;
    void *pc;
    uint32_t off;
    CheckedWhat what;
    bool writes, is_placed;
} CheckedQuestion;

enum { CHECKED_SEEN = 1 << 16 };
static CheckedSeen checked_seen[CHECKED_SEEN];
static uint32_t checked_used[CHECKED_SEEN];
static int checked_used_count;
static CheckedArea *checked_owns;
static int checked_own_count, checked_own_room;
static CheckedQuestion checked_questions[CHECKED_SEEN * (CHECKED_READERS + 1)];
static int checked_question_count;
static pthread_mutex_t checked_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t checked_skipped, checked_plans, checked_looks, checked_spent, checked_since;
/// Where functions begin. The release has no unwind tables and is stripped, and a table of the compiler would be new to the trimming of the link. But the compiler puts a call at the
/// entry of each function, so each function that a check runs through says itself where it stands: `checked_entries` has the places behind those calls.
enum { CHECKED_STARTS = 1 << 12, CHECKED_ENTRY_BYTES = 1 << 10 };
static uintptr_t checked_entries[CHECKED_STARTS];
static int checked_entry_count;
/// How many reads found no room.
static int checked_lost;
/// Somebody else is told when the layout of a prototype changes, so an answer need not compare it.
static bool checked_trusts_prototypes;
/// If this is set the answer has to ask for class and flags itself, but for the class of an object that it knows as the very same one. An answer of the JIT rests on objects that it has met
/// before and that keep both.
static bool (*checked_knows)(const JSObject *p);
static uintptr_t checked_frame;

CHECKED_QUIET static void checked_note(uintptr_t at, size_t size, bool writes, void *pc)
{
    if (likely(checked_phase == CHECKED_REST))
        return;
    while (size > 0) {
        uintptr_t eight = at & ~(uintptr_t)7;
        size_t from = at & 7, count = size < 8 - from ? size : 8 - from;
        uint8_t bits = (uint8_t)(((1u << count) - 1) << from);
        uint32_t i = (uint32_t)(eight * 0x9E3779B97F4A7C15ull >> 48);
        CheckedSeen *seen = NULL;
        for (int far = 0; far < 512 && !seen; far++, i = (i + 1) % CHECKED_SEEN)
            if (!checked_seen[i].at || checked_seen[i].at == eight)
                seen = &checked_seen[i];
        if (!seen) {
            checked_lost++;
        } else {
            if (!seen->at)
                checked_used[checked_used_count++] = (uint32_t)(seen - checked_seen);
            seen->at = eight;
            if (checked_phase == CHECKED_COMPARES) {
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
                if (k == seen->reader_count && k < CHECKED_READERS - 1)
                    seen->reader_count++;
                k = k < CHECKED_READERS ? k : CHECKED_READERS - 1;
                seen->readers[k] = pc;
                seen->bits[k] |= bits & ~seen->writes;
            }
        }
        at += count;
        size -= count;
    }
}

#define CHECKED_REPORTS(size)                                                                                                                                  \
    CHECKED_QUIET void __sanitizer_cov_load##size(void *at) { checked_note((uintptr_t)at, size, false, __builtin_return_address(0)); } \
    CHECKED_QUIET void __sanitizer_cov_store##size(void *at) { checked_note((uintptr_t)at, size, true, __builtin_return_address(0)); }
CHECKED_REPORTS(1)
CHECKED_REPORTS(2)
CHECKED_REPORTS(4)
CHECKED_REPORTS(8)
CHECKED_REPORTS(16)
/// Called at the entry of each function.
CHECKED_QUIET void __sanitizer_cov_trace_pc(void)
{
    const uintptr_t at = (uintptr_t)__builtin_return_address(0);
    if (likely(checked_phase != CHECKED_RUNS))
        return;
    for (uint32_t i = (uint32_t)(at * 0x9E3779B97F4A7C15ull >> 52), far = 0; far < CHECKED_STARTS; far++, i = (i + 1) % CHECKED_STARTS) {
        if (checked_entries[i] == at)
            return;
        if (!checked_entries[i]) {
            if (checked_entry_count == CHECKED_STARTS - 1)
                abort();
            checked_entries[i] = at;
            checked_entry_count++;
            return;
        }
    }
}
static int checked_compare(const void *a, const void *b)
{
    uintptr_t x = *(const uintptr_t *)a, y = *(const uintptr_t *)b;
    return x < y ? -1 : x > y;
}
/// The place behind the call at the entry of a function, read out of its code. 0 for one that is not there, because a program was made without it.
static uintptr_t checked_entry_of(const void *function)
{
    const uint8_t *code = function;
    for (int i = 0; i < CHECKED_ENTRY_BYTES; i++) {
        int32_t far;
        memcpy(&far, code + i + 1, sizeof(far));
        if (code[i] == 0xe8 && (uintptr_t)(code + i + 5) + far == (uintptr_t)__sanitizer_cov_trace_pc)
            return (uintptr_t)(code + i + 5);
    }
    return 0;
}
/// Whether an address of the program lies in one of these functions. Every function that has read something in this check has been entered in it, so the last entry in front of the
/// address belongs to its function.
static bool checked_is_in(uintptr_t pc, const void *const *functions, uintptr_t *entries, size_t count)
{
    uintptr_t entry = 0;
    for (int i = 0; i < CHECKED_STARTS; i++)
        if (checked_entries[i] <= pc && checked_entries[i] > entry)
            entry = checked_entries[i];
    for (size_t i = 0; entry && i < count; i++) {
        if (!entries[i])
            entries[i] = checked_entry_of(functions[i]);
        if (entries[i] == entry)
            return true;
    }
    return false;
}

static CHECKED_QUIET void checked_add(CheckedArea **list, int *count, int *room, CheckedArea area)
{
    if (*count == *room) {
        *room = *room * 2 + 4096;
        *list = realloc(*list, *room * sizeof(CheckedArea));
    }
    (*list)[(*count)++] = area;
}

/// The engine asks the system for each block when it is built with the address sanitizer. What the call gets itself is nobody else's, with all the room that the system has given.
static JSMallocFunctions checked_system;
static CHECKED_QUIET void checked_own(void *block, size_t size)
{
    if (checked_phase == CHECKED_RUNS && block)
        checked_add(&checked_owns, &checked_own_count, &checked_own_room, (CheckedArea){ (uintptr_t)block, (uintptr_t)block + max_int64(size, checked_system.js_malloc_usable_size(block)), NULL, CHECKED_FIXED });
}
static CHECKED_QUIET void *checked_calloc(void *opaque, size_t count, size_t size)
{
    void *block = checked_system.js_calloc(opaque, count, size);
    checked_own(block, count * size);
    return block;
}
static CHECKED_QUIET void *checked_malloc(void *opaque, size_t size)
{
    void *block = checked_system.js_malloc(opaque, size);
    checked_own(block, size);
    return block;
}
static CHECKED_QUIET void *checked_realloc(void *opaque, void *old, size_t size)
{
    void *block = checked_system.js_realloc(opaque, old, size);
    checked_own(block, size);
    return block;
}
/// Has to be called before the first answer is made.
static void checked_begin(JSRuntime *rt)
{
    if (rt->mf.js_malloc == checked_malloc)
        return;
    checked_system = rt->mf;
    rt->mf.js_calloc = checked_calloc;
    rt->mf.js_malloc = checked_malloc;
    rt->mf.js_realloc = checked_realloc;
}
/// Something of `of` lies here: whoever asks for an address in it has his answer. A text can stand here several times, and as that of an argument it counts as one.
static void checked_area(const void *from, size_t size, const void *of, CheckedWhat what)
{
    int low = 0, high = checked_question_count;
    if (!from || !size)
        return;
    while (low < high) {
        int middle = (low + high) / 2;
        if (checked_questions[middle].at < (uintptr_t)from)
            low = middle + 1;
        else
            high = middle;
    }
    for (CheckedQuestion *q = &checked_questions[low]; low < checked_question_count && q->at < (uintptr_t)from + size; low++, q++)
        if (!q->is_placed || what == CHECKED_TEXT) {
            q->is_placed = true;
            q->of = of;
            q->what = what;
            q->off = (uint32_t)(q->at - (uintptr_t)from);
        }
}

/// How often something is held stands in front of it. That and the marks of the collector beside it decide nothing that a script sees.
static void checked_counted(const void *p) { checked_area(js_rc((void *)p), (const char *)p - (const char *)js_rc((void *)p), p, CHECKED_COUNT); }

/// A text that somebody holds never changes. That of an argument is another one the next time, and no answer holds it.
static void checked_value(JSValueConst v, CheckedWhat what)
{
    int tag = JS_VALUE_GET_TAG(v);

    if (tag == JS_TAG_STRING || tag == JS_TAG_SYMBOL) {
        JSString *p = JS_VALUE_GET_STRING(v);
        checked_counted(p);
        checked_area(p, sizeof(*p), p, CHECKED_FIXED);
        if (p->kind != JS_STRING_KIND_NORMAL)
            checked_area(p + 1, sizeof(JSStringSlice), p, CHECKED_FIXED);
        checked_area(strv(p), ((size_t)p->len + !p->is_wide_char) << p->is_wide_char, p, tag == JS_TAG_SYMBOL ? CHECKED_FIXED : what);
    } else if (tag == JS_TAG_STRING_ROPE) {
        checked_area(JS_VALUE_GET_PTR(v), sizeof(JSStringRope), NULL, what);
        checked_value(JS_VALUE_GET_STRING_ROPE(v)->left, what);
        checked_value(JS_VALUE_GET_STRING_ROPE(v)->right, what);
    } else if (tag == JS_TAG_BIG_INT) {
        const JSBigInt *p = JS_VALUE_GET_PTR(v);
        checked_area(p, sizeof(*p) + p->len * sizeof(p->tab[0]), p, what);
    }
}

/// The members of a set. How they hang together, which places are empty, and how many stand on one of them says nothing that their number and their values do not say.
static void checked_members(const JSObject *p)
{
    struct list_head *el;

    checked_area(&p->u.map_state->records, sizeof(struct list_head), p, CHECKED_COUNT);
    list_for_each(el, &p->u.map_state->records) {
        const JSMapRecord *record = list_entry(el, JSMapRecord, link);
        checked_area(record, offsetof(JSMapRecord, key), p, CHECKED_COUNT);
        checked_area(&record->key, sizeof(JSValue), p, CHECKED_ENTRIES);
        checked_value(record->key, CHECKED_FIXED);
    }
}
static void checked_object(const JSObject *p)
{
    const JSShapeProperty *names = get_shape_prop(p->shape);

    checked_counted(p);
    checked_area(p, sizeof(*p), p, CHECKED_OBJECT);
    checked_area(p->prop, p->shape->prop_count * sizeof(JSProperty), p, CHECKED_VALUES);
    for (int i = 0; p->prop && i < p->shape->prop_count; i++)
        if (!(names[i].flags & JS_PROP_TMASK) && names[i].atom != JS_ATOM_NULL)
            checked_value(p->prop[i].u.value, CHECKED_FIXED);
        else if ((names[i].flags & JS_PROP_TMASK) == JS_PROP_VARREF)
            checked_value(*p->prop[i].u.var_ref->pvalue, CHECKED_FIXED);
    if (p->class_id == JS_CLASS_BYTECODE_FUNCTION && p->u.func.function_bytecode && p->u.func.var_refs)
        checked_area(p->u.func.var_refs, p->u.func.function_bytecode->closure_var_count * sizeof(JSVarRef *), p, CHECKED_FIXED);
    for (int i = 0; p->class_id == JS_CLASS_BYTECODE_FUNCTION && p->u.func.function_bytecode && p->u.func.var_refs && i < p->u.func.function_bytecode->closure_var_count; i++)
        if (p->u.func.var_refs[i])
            checked_counted(p->u.func.var_refs[i]);
    if (p->class_id == JS_CLASS_ARRAY && p->fast_array) {
        checked_area(p->u.array.u.values, p->u.array.count * sizeof(JSValue), p, CHECKED_ITEMS);
        for (uint32_t i = 0; i < p->u.array.count; i++)
            checked_value(p->u.array.u.values[i], CHECKED_FIXED);
    }
    if (p->class_id == JS_CLASS_SET && p->u.map_state)
        checked_members(p);
    if (p->class_id >= JS_CLASS_MAP && p->class_id <= JS_CLASS_WEAKSET && p->u.map_state)
        checked_area(p->u.map_state, sizeof(JSMapState), p, CHECKED_ENTRIES);
}

static void checked_bytecode(const JSFunctionBytecode *b)
{
    checked_counted(b);
    checked_area(b, sizeof(*b), b, CHECKED_FIXED);
    checked_area(b->byte_code_buf, b->byte_code_len, b, CHECKED_FIXED);
    checked_area(b->vardefs, (b->arg_count + b->var_count) * sizeof(JSVarDef), b, CHECKED_FIXED);
    checked_area(b->closure_var, b->closure_var_count * sizeof(JSClosureVar), b, CHECKED_FIXED);
    checked_area(b->cpool, b->cpool_count * sizeof(JSValue), b, CHECKED_FIXED);
    for (int i = 0; i < b->cpool_count; i++)
        checked_value(b->cpool[i], CHECKED_FIXED);
}

/// The text of a name is one and the same wherever the program has it, so an argument that is one can be the constant that the function reads. Whether a plan has asked for such an
/// argument is not seen here, only on probation and by the units.
static bool checked_is_name(JSValueConst v) { return JS_VALUE_GET_TAG(v) == JS_TAG_STRING && JS_VALUE_GET_STRING(v)->atom_type; }

/// Where the table of all layouts lay before the function ran: it can grow meanwhile.
static const void *checked_old_table;
static size_t checked_old_table_bytes;
/// Walks over everything that is there.
static void checked_look_around(JSContext *ctx, JSValueConst this_obj, int argc, JSValueConst *argv)
{
    JSRuntime *rt = ctx->rt;
    struct list_head *el;

    checked_area(rt->class_array, rt->class_count * sizeof(JSClass), NULL, CHECKED_FIXED);
    checked_area(rt->atom_array, rt->atom_size * sizeof(void *), NULL, CHECKED_FIXED);
    checked_area(rt->atom_hash, rt->atom_hash_size * sizeof(uint32_t), NULL, CHECKED_FIXED);
    checked_area(rt->shape_hash, rt->shape_hash_size * sizeof(JSShape *), NULL, CHECKED_TABLE);
    checked_area(checked_old_table, checked_old_table_bytes, NULL, CHECKED_TABLE);
    checked_area(rt->shape_history, sizeof(JSShapeHistory), NULL, CHECKED_TABLE);
    for (int i = 0; i < rt->atom_size; i++)
        if (!atom_is_free(rt->atom_array[i]))
            checked_value(JS_MKPTR(JS_TAG_STRING, rt->atom_array[i]), CHECKED_FIXED);
    list_for_each(el, &rt->context_list) {
        checked_counted(list_entry(el, JSContext, link));
        checked_area(list_entry(el, JSContext, link)->class_proto, rt->class_count * sizeof(JSValue), NULL, CHECKED_FIXED);
    }
    list_for_each(el, &rt->gc_obj_list) {
        const JSGCObjectHeader *gp = list_entry(el, JSGCObjectHeader, link);
        switch (JS_GC_TYPE(gp)) {
        case JS_GC_OBJ_TYPE_JS_OBJECT: checked_object((const JSObject *)gp); break;
        case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE: checked_bytecode((const JSFunctionBytecode *)gp); break;
        case JS_GC_OBJ_TYPE_SHAPE: {
            const JSShape *sh = (const JSShape *)gp;
            checked_counted(sh);
            checked_area(sh, (const char *)(get_shape_prop((JSShape *)gp) + sh->prop_size) - (const char *)sh, sh, CHECKED_SHAPE);
            break;
        }
        case JS_GC_OBJ_TYPE_VAR_REF:
            checked_counted(gp);
            checked_area(gp, sizeof(JSVarRef), gp, CHECKED_REF);
            checked_value(*((const JSVarRef *)gp)->pvalue, CHECKED_FIXED);
            break;
        default: break;
        }
    }
    checked_area(ctx, sizeof(*ctx), ctx, CHECKED_CONTEXT);
    checked_area(rt, sizeof(*rt), rt, CHECKED_RUNTIME);
#ifdef LOKMA_SHARES_NAMES
    if (rt->shared_names) {
        const JSString *last = rt->shared_names->str[JS_ATOM_END - 1];
        checked_area(rt->shared_names, (const char *)last + js_own_name_size(last->len) - (const char *)rt->shared_names, NULL, CHECKED_FIXED);
    }
#endif
    if (!checked_is_name(this_obj))
        checked_value(this_obj, CHECKED_TEXT);
    for (int i = 0; i < argc; i++)
        if (!checked_is_name(argv[i]))
            checked_value(argv[i], CHECKED_TEXT);
}

static bool checked_is_own(uintptr_t at)
{
    for (int i = checked_own_count - 1; i >= 0; i--)
        if (at >= checked_owns[i].from && at < checked_owns[i].to)
            return true;
    return false;
}

#define CHECKED_IS_AT(type, field) (off >= offsetof(type, field) && off < offsetof(type, field) + sizeof(((type *)0)->field))
/// Whether the comparison has read a byte.
static bool checked_was_compared(uintptr_t at)
{
    for (int i = 0; i < checked_used_count; i++)
        if (checked_seen[checked_used[i]].at == (at & ~(uintptr_t)7))
            return checked_seen[checked_used[i]].compared >> (at & 7) & 1;
    return false;
}
/// Where the flags of a realm lie that say whether lists are what they were at the start.
static uintptr_t checked_list_flags(const JSContext *ctx)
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
/// an answer that has asked for this flag. `Object.prototype` is one of them here, because whoever ends a walk early looks for `return` up to there: the unit is stricter and has cases for it.
static bool checked_asks_walking(JSContext *ctx, const CheckedQuestion *a, size_t off)
{
    static const int classes[] = { JS_CLASS_ARRAY, JS_CLASS_ARRAY_ITERATOR, JS_CLASS_ITERATOR, JS_CLASS_OBJECT };
    static const JSAtom names[] = { JS_ATOM_Symbol_iterator, JS_ATOM_next, JS_ATOM_return };

    if (!checked_was_compared(checked_list_flags(ctx)))
        return false;
    if (a->what == CHECKED_CONTEXT && CHECKED_IS_AT(JSContext, array_iterator_next))
        return true;
    if (a->what != CHECKED_OBJECT && a->what != CHECKED_VALUES)
        return false;
    for (size_t i = 0; i < countof(classes); i++) {
        JSObject *p = JS_VALUE_GET_OBJ(ctx->class_proto[classes[i]]);
        if (a->of == p && a->what == CHECKED_OBJECT && off >= sizeof(JSGCObjectHeader) && off < offsetof(JSObject, prop))
            return true;
        for (size_t k = 0; k < (i ? countof(names) : 1); k++) {
            JSProperty *pr;
            JSShapeProperty *prs = find_own_property(&pr, p, names[k]);
            if (!prs || (prs->flags & JS_PROP_TMASK))
                continue;
            if (a->what == CHECKED_VALUES ? a->of == p && off / sizeof(JSProperty) == (size_t)(pr - p->prop) : JS_VALUE_GET_TAG(pr->u.value) == JS_TAG_OBJECT && a->of == JS_VALUE_GET_OBJ(pr->u.value) && CHECKED_IS_AT(JSObject, class_id))
                return true;
        }
    }
    return false;
}


/// Whether a layout was compared by what is in it and not by its address: then only what was read of it was asked.
static bool checked_is_opened(const JSShape *shape)
{
    uintptr_t eight = (uintptr_t)&shape->proto;
    for (int i = 0; i < checked_used_count; i++)
        if (checked_seen[checked_used[i]].at == eight)
            return checked_seen[checked_used[i]].compared != 0;
    return false;
}

/// How a new object finds its layout: the table of all layouts, the links between them and the guesses about their room. A plan has the layout itself, and
/// what the function has found is compared with it.
static bool checked_finds_layout(const CheckedQuestion *a, size_t off)
{
    switch (a->what) {
    case CHECKED_TABLE: case CHECKED_COUNT: return true;
    case CHECKED_SHAPE: return CHECKED_IS_AT(JSShape, shape_hash_next) || CHECKED_IS_AT(JSShape, next_shape) || CHECKED_IS_AT(JSShape, births);
    case CHECKED_RUNTIME:
        return CHECKED_IS_AT(JSRuntime, hash_key) || CHECKED_IS_AT(JSRuntime, prop_hash_seed) || CHECKED_IS_AT(JSRuntime, shape_hash_mul) || CHECKED_IS_AT(JSRuntime, shape_hash_bits) || CHECKED_IS_AT(JSRuntime, shape_hash_size)
            || CHECKED_IS_AT(JSRuntime, shape_hash_count) || CHECKED_IS_AT(JSRuntime, shape_hash) || CHECKED_IS_AT(JSRuntime, shape_history) || CHECKED_IS_AT(JSRuntime, kept_shape_index) || CHECKED_IS_AT(JSRuntime, seen_coin)
            || CHECKED_IS_AT(JSRuntime, keeps_shapes) || CHECKED_IS_AT(JSRuntime, copied_shapes) || CHECKED_IS_AT(JSRuntime, learns_step) || CHECKED_IS_AT(JSRuntime, forgotten) || CHECKED_IS_AT(JSRuntime, forgets) || CHECKED_IS_AT(JSRuntime, t2_uses_prototypes);
    default: return false;
    }
}

/// The layout that every regular expression is born with. Its realm holds it, so nobody changes it in place.
static bool checked_is_of_expressions(const JSRuntime *rt, const JSShape *shape)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list)
        if (list_entry(el, JSContext, link)->regexp_shape == shape)
            return true;
    return false;
}


/// The text inside of an object of the class String is asked for by its layout: only that of `String.prototype` does not say that it answers for names itself, and its text is empty.
/// What never changes as long as its owner lives, and what lies behind an address that is asked for itself: a layout is only found through an object,
/// whose word for it is looked at.
static bool checked_is_fixed(const JSRuntime *rt, const CheckedQuestion *a, size_t off)
{
    if (checked_finds_layout(a, off))
        return true;
    switch (a->what) {
    case CHECKED_FIXED: return true;
    case CHECKED_SHAPE: return CHECKED_IS_AT(JSShape, header) || !checked_is_opened(a->of) || checked_is_of_expressions(rt, a->of);
    case CHECKED_OBJECT: {
        const JSObject *p = a->of;
        bool is_function = p->class_id == JS_CLASS_BYTECODE_FUNCTION || p->class_id == JS_CLASS_C_FUNCTION;
        return CHECKED_IS_AT(JSObject, header) || ((!checked_knows || checked_knows(p)) && CHECKED_IS_AT(JSObject, class_id)) || CHECKED_IS_AT(JSObject, prop) || (is_function && off >= offsetof(JSObject, u))
            || (checked_trusts_prototypes && p->is_prototype && CHECKED_IS_AT(JSObject, shape))
            || (p->class_id == JS_CLASS_ARRAY && !p->fast_array && CHECKED_IS_AT(JSObject, u.array.count))
            || (p->class_id == JS_CLASS_STRING && !p->shape->answers_names && off >= offsetof(JSObject, u));
    }
    case CHECKED_REF: return off < offsetof(JSVarRef, pvalue);
    case CHECKED_CONTEXT:
        return CHECKED_IS_AT(JSContext, rt) || CHECKED_IS_AT(JSContext, class_proto) || CHECKED_IS_AT(JSContext, array_ctor) || CHECKED_IS_AT(JSContext, regexp_shape) || CHECKED_IS_AT(JSContext, object_shape) || CHECKED_IS_AT(JSContext, array_shape) || CHECKED_IS_AT(JSContext, function_shape) || CHECKED_IS_AT(JSContext, global_obj) || CHECKED_IS_AT(JSContext, global_var_obj)
            || CHECKED_IS_AT(JSContext, interrupt_counter);
    case CHECKED_RUNTIME:
#ifdef LOKMA_SHARES_NAMES
        if (CHECKED_IS_AT(JSRuntime, shared_names))
            return true;
#endif
        return CHECKED_IS_AT(JSRuntime, class_array) || CHECKED_IS_AT(JSRuntime, class_count) || CHECKED_IS_AT(JSRuntime, atom_array) || CHECKED_IS_AT(JSRuntime, atom_size)
            || CHECKED_IS_AT(JSRuntime, atom_hash) || CHECKED_IS_AT(JSRuntime, atom_hash_size) || CHECKED_IS_AT(JSRuntime, current_stack_frame) || CHECKED_IS_AT(JSRuntime, stack_limit) || CHECKED_IS_AT(JSRuntime, steps_done);
    default: return false;
    }
}

static const char *checked_field(JSContext *ctx, const CheckedQuestion *a, size_t off, char *room, size_t size)
{
    static const char *const names[] = { "fixed", "object", "value of", "element", "layout", "captured variable", "entries", "text of an argument", "context", "runtime", "table of layouts", "count" };
    char name[64] = "";

    if (a->what == CHECKED_VALUES)
        JS_AtomGetStrRT(ctx->rt, name, sizeof(name), get_shape_prop(((const JSObject *)a->of)->shape)[off / sizeof(JSProperty)].atom);
    snprintf(room, size, "%s %s+%zu", names[a->what], name, a->what == CHECKED_VALUES ? off % sizeof(JSProperty) : off);
    return room;
}

/// Where the program lies, as its headers say it: symbols of the linker would be new to the trimming. What is only written before the program starts counts as fixed.
enum { CHECKED_LOADS = 16 };
static struct {
    uintptr_t from, to;
    bool is_fixed;
} checked_loads[CHECKED_LOADS];
static int checked_load_count;
static uintptr_t checked_begins, checked_shift;
static void checked_read_headers(void)
{
    const Elf64_Phdr *headers = (const Elf64_Phdr *)getauxval(AT_PHDR);
    const int count = (int)getauxval(AT_PHNUM);

    for (int i = 0; i < count; i++)
        if (headers[i].p_type == PT_PHDR)
            checked_shift = (uintptr_t)headers - headers[i].p_vaddr;
    checked_begins = UINTPTR_MAX;
    for (int late = 0; late < 2; late++)
        for (int i = 0; i < count && checked_load_count < CHECKED_LOADS; i++) {
            if (headers[i].p_type != (late ? PT_LOAD : PT_GNU_RELRO))
                continue;
            const uintptr_t from = checked_shift + headers[i].p_vaddr;
            checked_loads[checked_load_count].from = from;
            checked_loads[checked_load_count].to = from + headers[i].p_memsz;
            checked_loads[checked_load_count++].is_fixed = !late || !(headers[i].p_flags & PF_W);
            checked_begins = late && from < checked_begins ? from : checked_begins;
        }
}
/// 0 for an address that is not in the program, 1 for something fixed in it, 2 for a variable of it.
static int checked_program_has(uintptr_t at)
{
    for (int i = 0; i < checked_load_count; i++)
        if (at >= checked_loads[i].from && at < checked_loads[i].to)
            return checked_loads[i].is_fixed ? 1 : 2;
    return 0;
}

/// The name that stands for an address in the program's own list of names. No other program is asked, because a test may not start any.
static const char *checked_name_of(uintptr_t at)
{
    static char *file;
    static uintptr_t base;

    if (!file) {
        FILE *self = fopen("/proc/self/exe", "rb");
        long size = self && !fseek(self, 0, SEEK_END) ? ftell(self) : 0;
        file = calloc(1, size + 1);
        if (!size || fseek(self, 0, SEEK_SET) || fread(file, 1, size, self) != (size_t)size)
            abort();
        fclose(self);
        base = checked_shift;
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
static bool checked_asks_kind(const CheckedQuestion *a, size_t off, uintptr_t pc)
{
    static const void *const asking[] = { JS_CallInternal, JS_Call, JS_IsFunction, JS_HasProperty, JS_GetPrototype, JS_GetPropertyInternal, JS_GetOwnPropertyInternal2, JS_ToBoolFree, JS_IsHTMLDDA, js_is_array,
        js_object_hasOwnProperty, js_operator_typeof };
    static uintptr_t entries[countof(asking)];

    return !checked_knows && a->what == CHECKED_OBJECT && off >= sizeof(JSGCObjectHeader) && off < offsetof(JSObject, class_id) && checked_is_in(pc, asking, entries, countof(asking));
}

/// Whether lists are filled in the usual way, asked by those who add an element: JSRuntime.surroundings counts when it changes. The flag beside it says how lists are walked, and that is asked.
static bool checked_asks_filling(const CheckedQuestion *a, size_t off, uintptr_t pc)
{
    static const void *const filling[] = { JS_SetPropertyValue, js_array_push, JS_CallInternal };
    static uintptr_t entries[countof(filling)];

    return checked_knows && a->what == CHECKED_CONTEXT && off < offsetof(JSContext, array_shape) && checked_is_in(pc, filling, entries, countof(filling));
}

/// What a call writes and takes back or what only counts calls: the frame that runs, and the counters that say when to ask whether to stop.
static bool checked_is_no_effect(const CheckedQuestion *a, size_t off)
{
    return checked_finds_layout(a, off) || (a->what == CHECKED_RUNTIME && (CHECKED_IS_AT(JSRuntime, current_stack_frame) || CHECKED_IS_AT(JSRuntime, steps_done))) || (a->what == CHECKED_CONTEXT && CHECKED_IS_AT(JSContext, interrupt_counter));
}

/// Functions whose reads and writes decide nothing that a script sees: they count references, find memory and let go of it.
static bool checked_keeps_house(uintptr_t pc)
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
    static uintptr_t entries[countof(house)];

    return checked_is_in(pc, house, entries, countof(house));
}

/// Writes a line past everything that a program has done to its streams, and ends the process.
static _Noreturn void checked_say_and_end(const char *text)
{
    dprintf(2, "\n%s\n", text);
    abort();
}
static void checked_function_name(JSContext *ctx, const JSFunctionBytecode *b, char *room, size_t size)
{
    char name[80], file[200];
    JS_AtomGetStrRT(ctx->rt, name, sizeof(name), b->func_name);
    JS_AtomGetStrRT(ctx->rt, file, sizeof(file), b->filename);
    snprintf(room, size, "%s (%s:%d) %.*s", name, file, b->line_num, b->source ? min_int(b->source_len, 300) : 0, b->source ? b->source : "");
}
static _Noreturn void checked_ends(JSContext *ctx, const JSFunctionBytecode *b, const char *what)
{
    char name[640], line[900];
    checked_function_name(ctx, b, name, sizeof(name));
    snprintf(line, sizeof(line), "rehearsed calls: %s in %s", what, name);
    checked_say_and_end(line);
}

/// Ends the process if the function has touched something that the comparison has not. The table of names can have grown while the function ran, and then nobody knows the old one
/// any more, which is only read to find a name.
static void checked_judge(JSContext *ctx, JSValueConst this_obj, int argc, JSValueConst *argv, const JSFunctionBytecode *b, const char *kind)
{
    static const void *const new_name[] = { __JS_NewAtom };
    static uintptr_t new_name_entry[1];
    char room[200], name[640], line[1400];

    checked_question_count = 0;
    for (int i = 0; i < checked_used_count; i++) {
        const CheckedSeen *seen = &checked_seen[checked_used[i]];
        for (int reader = 0; reader <= seen->reader_count; reader++) {
            const bool writes = reader == seen->reader_count;
            int bits = writes ? seen->writes : seen->bits[reader] & ~seen->compared;
            uintptr_t at = bits ? seen->at + __builtin_ctz(bits) : 0;
            void *pc = writes ? seen->writer : seen->readers[reader];
            if (!bits || (at < checked_frame && at > checked_frame - (64 << 20)) || checked_program_has(at) == 1)
                continue;
            if (checked_is_own(at) || checked_keeps_house((uintptr_t)pc - 1) || at - (uintptr_t)&checked_phase < sizeof(checked_phase) || (writes && at - (uintptr_t)&js_joins < sizeof(js_joins)))
                continue;
            checked_questions[checked_question_count++] = (CheckedQuestion){ .at = at, .pc = pc, .writes = writes };
        }
    }
    if (!checked_question_count)
        return;
    qsort(checked_questions, checked_question_count, sizeof(CheckedQuestion), checked_compare);
    checked_look_around(ctx, this_obj, argc, argv);
    for (int i = 0; i < checked_question_count; i++) {
        const CheckedQuestion *q = &checked_questions[i];
        if (!q->is_placed && checked_is_in((uintptr_t)q->pc - 1, new_name, new_name_entry, 1))
            continue;
        if (q->is_placed && (q->writes ? checked_is_no_effect(q, q->off) : checked_asks_walking(ctx, q, q->off) || checked_is_fixed(ctx->rt, q, q->off) || checked_asks_kind(q, q->off, (uintptr_t)q->pc - 1) || checked_asks_filling(q, q->off, (uintptr_t)q->pc - 1)))
            continue;
        if (q->is_placed)
            checked_field(ctx, q, q->off, room, sizeof(room));
        else
            snprintf(room, sizeof(room), "%s", checked_program_has(q->at) ? checked_name_of(q->at) : q->at >= checked_frame && q->at < checked_frame + (64 << 20) ? "the frame of a caller" : "something unknown");
        checked_function_name(ctx, b, name, sizeof(name));
        snprintf(line, sizeof(line), "rehearsed calls: %s forgets that the function %s %s, in %s (%p, the program begins at %p). It is %s", kind, q->writes ? "WRITES" : "reads", room,
            checked_name_of((uintptr_t)q->pc - 1), (void *)((char *)q->pc - 1), (void *)checked_begins, name);
        checked_say_and_end(line);
    }
}

/// A line for the log whenever twice as much was checked, because the program ends without a word to anybody. The last line of a process counts.
static void checked_say_how_much(void)
{
    const char *path = getenv("LOKMA_CHECKED_LOG");
    char line[200];
    int file = path ? open(path, O_WRONLY | O_APPEND | O_CREAT, 0666) : open("/tmp/lokma-checked.log", O_WRONLY | O_APPEND);
    if (file < 0)
        return;
    int length = snprintf(line, sizeof(line), "process %d plans %llu answers %llu skipped %llu lost %d ms %llu\n", (int)getpid(), (unsigned long long)checked_plans, (unsigned long long)checked_looks, (unsigned long long)checked_skipped,
        checked_lost, (unsigned long long)(checked_spent / 1000000));
    if (write(file, line, length) < 0)
        checked_skipped++;
    close(file);
}

/// Whether there is time for one more check, and nobody else is at it.
static bool checked_takes_turn(JSRuntime *rt)
{
    uint64_t now = js__hrtime_ns();
    if (checked_phase != CHECKED_REST)
        return false;
    if (pthread_mutex_trylock(&checked_lock)) {
        __atomic_fetch_add(&checked_skipped, 1, __ATOMIC_RELAXED);
        return false;
    }
    if (!checked_since) {
        checked_since = now;
        checked_read_headers();
    }
    if (checked_spent > 1000000000 && checked_spent > (now - checked_since) / 4) {
        checked_skipped++;
        pthread_mutex_unlock(&checked_lock);
        return false;
    }
    checked_begin(rt);
    return true;
}

/// Two texts that say the same are one, as for a script. A plan can give something new, and that is compared as on probation.
static bool checked_is_same(JSContext *ctx, JSValueConst a, JSValueConst b)
{
#ifdef LOKMA_PLANS
    return p_is_alike(ctx, a, b);
#endif
    if (!JS_IsString(a) || !JS_IsString(b))
        return js_same_value(ctx, a, b);
    JSValue x = JS_ToString(ctx, a), y = JS_ToString(ctx, b);
    bool is_same = JS_IsException(x) || JS_IsException(y) || !js_string_compare(JS_VALUE_GET_STRING(x), JS_VALUE_GET_STRING(y));
    JS_FreeValue(ctx, x);
    JS_FreeValue(ctx, y);
    return is_same;
}

/// Who listens to blocks that are let go reads his own memory, as the heap snapshot does with its table of numbers. That is nothing of the function.
static JSFreeHook *checked_listener;
static CHECKED_QUIET void checked_on_free(JSRuntime *rt, void *block)
{
    const int phase = checked_phase;
    checked_phase = CHECKED_REST;
    checked_listener(rt, block);
    checked_phase = phase;
}

/// Runs `compares`, and then the function, which has to give `given`.
static CHECKED_QUIET void checked_run(JSContext *ctx, JSObject *f, JSValueConst this_obj, int argc, const JSValue *argv, bool (*compares)(const void *answer, int argc, const JSValue *argv), const void *answer, JSValueConst given, const char *kind)
{
    JSRuntime *rt = ctx->rt;
    size_t threshold = rt->malloc_gc_threshold;
    int counter = ctx->interrupt_counter;
    uint64_t began = js__hrtime_ns();

    for (int i = 0; i < checked_used_count; i++)
        checked_seen[checked_used[i]] = (CheckedSeen){ 0 };
    checked_used_count = checked_own_count = 0;
    if (checked_entry_count)
        memset(checked_entries, 0, sizeof(checked_entries));
    checked_entry_count = 0;
    checked_frame = (uintptr_t)__builtin_frame_address(0);
    checked_phase = CHECKED_COMPARES;
    bool holds = compares(answer, argc, argv);
    checked_phase = CHECKED_REST;
    rt->malloc_gc_threshold = SIZE_MAX;
    ctx->interrupt_counter = INT32_MAX;
    checked_listener = rt->free_hook;
    rt->free_hook = checked_listener ? checked_on_free : NULL;
    checked_old_table = rt->shape_hash;
    checked_old_table_bytes = rt->shape_hash_size * sizeof(JSShape *);
    checked_phase = CHECKED_RUNS;
    JSValue real = JS_CallInternal(ctx, JS_MKPTR(JS_TAG_OBJECT, f), this_obj, JS_UNDEFINED, argc, (JSValueConst *)argv, JS_CALL_FLAG_COPY_ARGV);
    checked_phase = CHECKED_REST;
    rt->free_hook = checked_listener;
    rt->malloc_gc_threshold = threshold;
    ctx->interrupt_counter = counter;
    checked_judge(ctx, this_obj, argc, (JSValueConst *)argv, f->u.func.function_bytecode, kind);
    if (!holds)
        checked_ends(ctx, f->u.func.function_bytecode, "an answer that was just made does not hold");
    if (JS_IsException(real))
        checked_ends(ctx, f->u.func.function_bytecode, "an answer stands where the function throws");
    if (!checked_is_same(ctx, real, given))
        checked_ends(ctx, f->u.func.function_bytecode, "an answer is not that of the function");
    JS_FreeValue(ctx, real);
    checked_spent += js__hrtime_ns() - began;
    if (!((checked_plans + checked_looks) & (checked_plans + checked_looks - 1)))
        checked_say_how_much();
}

#ifdef LOKMA_JIT
static no_inline bool checked_answer_holds(const void *answer, int argc, const JSValue *argv)
{
    const T2Answer *a = answer;
    T2Key keys[T2_MOST_ARGS];
    uint32_t slot;
    return t2_keys_of(a->modes, argc, argv, keys, &slot) && t2_is_same_key(a->keys, keys, argc) && t2_is_still_true(a);
}
/// An answer that the JIT remembers. Who is told of a change need not compare the layout of a prototype.
static void checked_answer(JSContext *ctx, JSObject *f, int argc, const JSValue *argv, const void *answer)
{
    if (!checked_takes_turn(ctx->rt))
        return;
    checked_trusts_prototypes = true;
    checked_looks++;
    checked_run(ctx, f, JS_UNDEFINED, argc, argv, checked_answer_holds, answer, ((const T2Answer *)answer)->answer, "a remembered answer");
    pthread_mutex_unlock(&checked_lock);
}
#endif

typedef struct CheckedPlan {
    JSContext *ctx;
    JSValue function;
    JSValueConst this_obj;
    PPlan *plan;
} CheckedPlan;
static CHECKED_QUIET void checked_note_text(JSValueConst v)
{
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING)
        checked_note((uintptr_t)strv(JS_VALUE_GET_STRING(v)), (size_t)JS_VALUE_GET_STRING(v)->len << JS_VALUE_GET_STRING(v)->is_wide_char, false, NULL);
}
/// Says for each line which value and which text it has read as a whole, and plays the plan. Two texts that are put together go into the answer whole, although nobody reads their letters for it.
static CHECKED_QUIET no_inline bool checked_plan_holds(const void *answer, int argc, const JSValue *argv)
{
    const CheckedPlan *q = answer;
    const PHeld held = { q->plan->held, q->plan->passports };
    JSValue *s = calloc(q->plan->slot_count, sizeof(JSValue)), given;

    s[0] = q->function;
    s[1] = unsafe_unconst(q->this_obj);
    checked_note((uintptr_t)argv, q->plan->argc * sizeof(JSValue), false, NULL);
    for (int i = 0; i < q->plan->argc; i++)
        s[2 + i] = argv[i];
    for (int i = 0; i < q->plan->line_count; i++) {
        const PLine *line = &q->plan->lines[i];
        const JSObject *p = line->op == P_LOAD || line->op == P_BOUND || line->op == P_ITEM || line->op == P_CELL || line->op == P_MEMBER ? JS_VALUE_GET_OBJ(s[line->a]) : NULL;
        const JSValue *from = line->op == P_LOAD ? &p->prop[line->b].u.value : line->op == P_BOUND ? p->prop[line->b].u.var_ref->pvalue : line->op == P_ITEM ? &p->u.array.u.values[line->b]
            : line->op == P_CELL ? p->u.func.var_refs[line->b]->pvalue : line->op == P_MEMBER ? p_member(p->u.map_state, line->b) : NULL;
        if (from)
            checked_note((uintptr_t)from, sizeof(JSValue), false, NULL);
        if (line->op >= P_FILLS && line->op < P_COMPUTE)
            p_fill(q->ctx, held, line->op, line, s);
        if (line->op == P_TEXT || line->op == P_COMPARE || line->op == P_COMPUTE)
            checked_note_text(s[line->a]);
        if (line->op == P_COMPARE || line->op == P_COMPUTE)
            checked_note_text(s[line->b]);
    }
    free(s);
    if (!p_replay(q->ctx, q->plan, q->function, q->this_obj, vc((JSValue *)argv), &given))
        return false;
    JS_FreeValue(q->ctx, given);
    return true;
}
/// The plan without its births: all that it asks, and then nothing. What is born would read layouts that nobody has asked for.
static PPlan *checked_only_questions(JSRuntime *rt, PPlan *plan)
{
    PLine *lines = calloc(plan->line_count * 2 + 1, sizeof(PLine));
    int count = 0;

    while (plan->lines[count].op < P_BEAR) {
        lines[count] = plan->lines[count];
        count++;
    }
    for (int i = 0, asked = count; i < asked; i++)
        if (lines[i].op == P_COMPUTE)
            lines[count++] = (PLine){ P_DROP, 0, lines[i].to, 0, 0 };
    lines[count++] = (PLine){ P_GIVE, 0, 0, 0, 0 };
    plan->is_playing = true;
    PPlan *made = p_new_plan(rt, plan->argc, plan->slot_count, plan->held, plan->held_count, plan->passports, plan->passport_count, lines, count, plan->settled, plan->settled_count, NULL, 0);
    plan->is_playing = false;
    free(lines);
    return made;
}
/// The function itself and what the plan holds are the very same objects in each call.
static const CheckedPlan *checked_asked;
static bool checked_is_known(const JSObject *p)
{
    bool knows = p == JS_VALUE_GET_OBJ(checked_asked->function);
    for (int i = 0; i < checked_asked->plan->held_count && !knows; i++)
        knows = JS_VALUE_GET_TAG(checked_asked->plan->held[i]) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(checked_asked->plan->held[i]) == p;
    return knows;
}
/// The engine makes `next` and its like when somebody reads them for the first time, which is a change of a layout and none of the program. A plan does not read them, so they are made before.
static void checked_make_steps(JSContext *ctx)
{
    static const int classes[] = { JS_CLASS_ARRAY, JS_CLASS_ARRAY_ITERATOR, JS_CLASS_MAP_ITERATOR, JS_CLASS_SET_ITERATOR, JS_CLASS_ITERATOR };
    static const JSAtom names[] = { JS_ATOM_next, JS_ATOM_Symbol_iterator };
    for (size_t i = 0; i < countof(classes) * countof(names); i++) {
        JSObject *p = JS_VALUE_GET_OBJ(ctx->class_proto[classes[i / countof(names)]]);
        JSProperty *pr;
        JSShapeProperty *prs = find_own_property(&pr, p, names[i % countof(names)]);
        if (prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT)
            JS_FreeValue(ctx, JS_GetProperty(ctx, JS_MKPTR(JS_TAG_OBJECT, p), names[i % countof(names)]));
    }
}
static void checked_plan(JSContext *ctx, JSObject *f, JSValueConst this_obj, int argc, JSValueConst *argv, void *plan)
{
    CheckedPlan q = { ctx, JS_MKPTR(JS_TAG_OBJECT, f), this_obj, plan };
    JSValue given;
    const bool was_shut = ctx->rt->plans->is_shut;

    if (!checked_takes_turn(ctx->rt))
        return;
    if (getenv("LOKMA_CHECKED_PLANT"))
        for (int i = 0; i < q.plan->line_count; i++)
            if (q.plan->lines[i].op == P_PASS)
                *(PLine *)&q.plan->lines[i] = (PLine){ P_KIND, P_OBJECT, q.plan->lines[i].a, 0, 0 };
    ctx->rt->plans->is_shut = true;
    checked_trusts_prototypes = false;
    checked_make_steps(ctx);
    checked_plans++;
    checked_asked = &q;
    if (!p_replay(ctx, q.plan, q.function, this_obj, argv, &given))
        checked_ends(ctx, f->u.func.function_bytecode, "a plan that was just made does not hold");
    q.plan = checked_only_questions(ctx->rt, plan);
    if (q.plan) {
        checked_knows = checked_is_known;
        checked_run(ctx, f, this_obj, argc, (const JSValue *)argv, checked_plan_holds, &q, given, "a plan");
        checked_knows = NULL;
        p_free_plan(ctx->rt, q.plan);
    }
    JS_FreeValue(ctx, given);
    ctx->rt->plans->is_shut = was_shut;
    pthread_mutex_unlock(&checked_lock);
}

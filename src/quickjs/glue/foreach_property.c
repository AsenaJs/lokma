#include "../lokma.h"
#include "../module_live.h"
#include "../module.h"

/// Which properties of an object `console.log`, `Bun.inspect` and the snapshots of `bun:test` show, in which order, and
/// what they show of an accessor.
///
/// The output has to be that of JavaScriptCore, where two walks exist. The quick one takes an ordinary object without
/// accessors and indices as it was built: a symbol stands between the strings that were added before and after it. The
/// other one lists indices, strings and symbols, and reads each property through the object. They also differ in what
/// they do with `Symbol.toStringTag` and `__esModule`, and in where a chain of prototypes ends.

typedef void ForeachPropertyEach(JSContext *ctx, void *context, const EncodedSlice *key, LkValue value, bool is_symbol, bool is_private_symbol);

LkValue Lokma__GetterSetter__create(JSContext *ctx, LkValue getter, LkValue setter);
bool JSGlobalObject__clearExceptionExceptTermination(JSContext *ctx);

#define FOREACH_PROPERTY_PROTOTYPES 5

typedef struct ForeachPropertyAtoms {
    JSAtom *atoms;
    uint32_t length;
    uint32_t capacity;
} ForeachPropertyAtoms;

typedef struct ForeachPropertyWalk {
    JSContext *ctx;
    JSValueConst object;
    void *context;
    ForeachPropertyEach *each;
    bool skips_indices;
    bool calls_own_getters;
    JSAtom es_module;
    ForeachPropertyAtoms visited;
    uint32_t *slots;
    uint32_t slot_count;
} ForeachPropertyWalk;

typedef struct ForeachPropertyFound {
    JSAtom atom;
    JSValue value;
    bool is_read_later;
} ForeachPropertyFound;

typedef struct ForeachPropertyName {
    JSAtom atom;
    JSValue text;
    LkStringView view;
    uint32_t index;
} ForeachPropertyName;

static void *foreach_property_grow(void *memory, size_t count, size_t size)
{
    void *grown = realloc(memory, count * size);
    if (!grown)
        abort();
    return grown;
}

static void foreach_property_atoms_add(JSContext *ctx, ForeachPropertyAtoms *list, JSAtom atom)
{
    if (list->length == list->capacity) {
        list->capacity = list->capacity ? list->capacity * 2 : 16;
        list->atoms = foreach_property_grow(list->atoms, list->capacity, sizeof(*list->atoms));
    }
    list->atoms[list->length++] = JS_DupAtom(ctx, atom);
}

static void foreach_property_atoms_free(JSContext *ctx, ForeachPropertyAtoms *list)
{
    for (uint32_t i = 0; i < list->length; i++)
        JS_FreeAtom(ctx, list->atoms[i]);
    free(list->atoms);
    *list = (ForeachPropertyAtoms){ 0 };
}

static uint32_t foreach_property_slot(const ForeachPropertyWalk *walk, JSAtom atom)
{
    uint32_t at = (atom * 0x9e3779b1u) & (walk->slot_count - 1);
    while (walk->slots[at] && walk->visited.atoms[walk->slots[at] - 1] != atom)
        at = (at + 1) & (walk->slot_count - 1);
    return at;
}

/// True for a name that no property before had.
static bool foreach_property_visit(ForeachPropertyWalk *walk, JSAtom atom)
{
    if (2 * (walk->visited.length + 1) > walk->slot_count) {
        walk->slot_count = walk->slot_count ? walk->slot_count * 2 : 32;
        walk->slots = foreach_property_grow(walk->slots, walk->slot_count, sizeof(*walk->slots));
        memset(walk->slots, 0, walk->slot_count * sizeof(*walk->slots));
        for (uint32_t i = 0; i < walk->visited.length; i++)
            walk->slots[foreach_property_slot(walk, walk->visited.atoms[i])] = i + 1;
    }
    uint32_t at = foreach_property_slot(walk, atom);
    if (walk->slots[at])
        return false;
    foreach_property_atoms_add(walk->ctx, &walk->visited, atom);
    walk->slots[at] = walk->visited.length;
    return true;
}

static bool foreach_property_is_index(JSContext *ctx, JSAtom atom)
{
    uint32_t index;
    return JS_AtomIsArrayIndex(ctx, &index, atom);
}

static JSContext *foreach_property_realm_of_global(JSRuntime *rt, JSValueConst object)
{
    struct list_head *link;
    list_for_each(link, &rt->context_list) {
        JSContext *realm = list_entry(link, JSContext, link);
        if (JS_VALUE_GET_TAG(realm->global_obj) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(realm->global_obj) == JS_VALUE_GET_OBJ(object))
            return realm;
    }
    return NULL;
}

/// `Object.prototype` and `Function.prototype` of any realm, and the global object of another one.
static bool foreach_property_ends_walk(JSContext *ctx, JSValueConst prototype)
{
    JSObject *p = JS_VALUE_GET_OBJ(prototype);
    struct list_head *link;
    list_for_each(link, &ctx->rt->context_list) {
        JSContext *realm = list_entry(link, JSContext, link);
        JSValueConst ends[] = { realm->class_proto[JS_CLASS_OBJECT], realm->function_proto };
        for (size_t i = 0; i < countof(ends); i++)
            if (JS_VALUE_GET_TAG(ends[i]) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(ends[i]) == p)
                return true;
    }
    JSContext *realm = foreach_property_realm_of_global(ctx->rt, prototype);
    return realm && realm != ctx;
}

/// If JavaScriptCore keeps all properties of such an object in its structure, and none of them is an accessor or has an
/// index for a name.
static bool foreach_property_is_quick(JSContext *ctx, JSValueConst object)
{
    JSObject *p = JS_VALUE_GET_OBJ(object);
    if (js_is_exotic(p) || js_has_fast_elements(p) || JS_IsFunction(ctx, object))
        return false;
    switch (js_class_of(p)) {
    case JS_CLASS_ARRAY:
    case JS_CLASS_ERROR:
    case JS_CLASS_STRING:
    case JS_CLASS_ARGUMENTS:
    case JS_CLASS_MAPPED_ARGUMENTS:
    case JS_CLASS_MODULE_NS:
    case JS_CLASS_REGEXP:
    case JS_CLASS_PROXY:
        return false;
    }
    if (foreach_property_realm_of_global(ctx->rt, object))
        return false;
    JSOwnWalk names = js_own_walk(p);
    for (int i = 0; i < js_own_walk_end(&names); i++) {
        if (js_own_walk_name(&names, i) == JS_ATOM_NULL)
            continue;
        if ((js_own_walk_attributes(&names, i) & JS_PROP_TMASK) == JS_PROP_GETSET || js_own_walk_name(&names, i) == JS_ATOM___proto__ || foreach_property_is_index(ctx, js_own_walk_name(&names, i)))
            return false;
    }
    return true;
}

static bool foreach_property_is_bare(JSValueConst object)
{
    JSOwnWalk names = js_own_walk(JS_VALUE_GET_OBJ(object));
    for (int i = 0; i < js_own_walk_end(&names); i++)
        if (js_own_walk_name(&names, i) != JS_ATOM_NULL)
            return false;
    return true;
}

/// Looks up the chain for `atom`, as a read does, without calling a getter. A proxy answers through its `get` trap, and
/// then the property is one with a value. A numeric name ends at a typed array; `JS_AtomIsNumericIndex` does not count
/// `NaN` as one. 1 if it is there, 0 if not, -1 with an exception pending.
static int foreach_property_find(JSContext *ctx, JSValueConst object, JSAtom atom, JSPropertyDescriptor *found)
{
    JSValue holder = js_dup(object);
    int result;
    for (;;) {
        JSObject *p = JS_VALUE_GET_OBJ(holder);
        if (js_class_of(p) == JS_CLASS_PROXY) {
            JSValue value = JS_GetPropertyInternal(ctx, holder, atom, object, false);
            *found = (JSPropertyDescriptor){ .flags = JS_PROP_C_W_E, .value = value, .getter = JS_UNDEFINED, .setter = JS_UNDEFINED };
            result = JS_IsException(value) ? -1 : 1;
            break;
        }
        result = JS_GetOwnPropertyInternal(ctx, found, p, atom);
        if (!result && is_typed_array(js_class_of(p))) {
            int is_numeric = atom == JS_ATOM_NaN ? 1 : JS_AtomIsNumericIndex(ctx, atom);
            if (is_numeric) {
                result = is_numeric < 0 ? -1 : 0;
                break;
            }
        }
        if (result || !js_proto_of(p))
            break;
        JSValue prototype = js_dup(JS_MKPTR(JS_TAG_OBJECT, js_proto_of(p)));
        JS_FreeValue(ctx, holder);
        holder = prototype;
    }
    JS_FreeValue(ctx, holder);
    return result;
}

/// Whether it is the getter of `Symbol.prototype.description`, the one of the language that JavaScriptCore makes a custom accessor.
static bool foreach_property_is_description(JSValueConst getter)
{
    if (!JS_IsObject(getter) || js_class_of(JS_VALUE_GET_OBJ(getter)) != JS_CLASS_C_FUNCTION)
        return false;
    return js_fields(JS_VALUE_GET_OBJ(getter), cfunc).c_function.getter == js_symbol_get_description;
}

/// What is shown for a property that was found. A getter of a native class counts as a value: JavaScriptCore calls it
/// a custom accessor and reads it. Of other accessors the pair of functions is shown, unless `calls_getter`.
/// `JS_EXCEPTION`: the termination is pending.
static JSValue foreach_property_value(JSContext *ctx, JSValueConst object, const JSPropertyDescriptor *found, bool calls_getter)
{
    if (!(found->flags & JS_PROP_GETSET))
        return js_dup(found->value);
    JSClassID class_id;
    bool is_native = (JS_GetAnyOpaque(found->getter, &class_id) && class_id == lk_runtime(ctx)->host_function_class)
        || foreach_property_is_description(found->getter) || lk_module_is_field_getter(found->getter);
    if (is_native || calls_getter) {
        if (JS_IsUndefined(found->getter))
            return JS_UNDEFINED;
        JSValue value = JS_Call(ctx, found->getter, object, 0, NULL);
        if (!JS_IsException(value))
            return value;
        if (!JSGlobalObject__clearExceptionExceptTermination(ctx))
            return JS_EXCEPTION;
        if (is_native)
            return JS_UNDEFINED;
    }
    LkValue accessor = Lokma__GetterSetter__create(ctx, JS_IsUndefined(found->getter) ? LK_EMPTY : lk_peek(found->getter),
        JS_IsUndefined(found->setter) ? LK_EMPTY : lk_peek(found->setter));
    return accessor == LK_EMPTY ? JS_EXCEPTION : lk_dup(accessor);
}

/// A plain read of a property that was found, with `object` as the receiver. No getter gives `undefined`.
static JSValue foreach_property_read(JSContext *ctx, JSValueConst object, const JSPropertyDescriptor *found)
{
    if (!(found->flags & JS_PROP_GETSET))
        return js_dup(found->value);
    return JS_IsUndefined(found->getter) ? JS_UNDEFINED : JS_Call(ctx, found->getter, object, 0, NULL);
}

static EncodedSlice foreach_property_slice(const LkStringView *view)
{
    return (EncodedSlice){
        (const unsigned char *)((uintptr_t)view->characters | (view->is_16_bit ? LK_SLICE_UTF16 : 0)),
        view->length,
    };
}

/// Takes `value`. False if an exception is pending afterwards.
static bool foreach_property_give(JSContext *ctx, JSAtom atom, JSValue value, void *context, ForeachPropertyEach *each)
{
    LkValue shown = lk_own(ctx, value);
    JSValue text = JS_AtomToString(ctx, atom);
    LkStringView view;
    if (!JS_IsException(text) && lk_view(ctx, text, &view)) {
        EncodedSlice key = foreach_property_slice(&view);
        each(ctx, context, &key, shown, JS_AtomGetKind(ctx, atom) == JS_ATOM_KIND_SYMBOL, false);
    }
    JS_FreeValue(ctx, text);
    return !JS_HasException(ctx);
}

/// The names of the own properties: indices, strings, symbols. Without indices an array costs nothing per element.
static bool foreach_property_list(JSContext *ctx, ForeachPropertyAtoms *list, JSValueConst object, bool only_enumerable, bool skips_indices)
{
    JSObject *p = JS_VALUE_GET_OBJ(object);
    if (skips_indices && (js_has_fast_elements(p) || js_class_of(p) == JS_CLASS_ARRAY || js_class_of(p) == JS_CLASS_STRING || is_typed_array(js_class_of(p)))) {
        for (int kind = JS_ATOM_KIND_STRING; kind <= JS_ATOM_KIND_SYMBOL; kind++) {
            JSOwnWalk names = js_own_walk(p);
            for (int i = 0; i < js_own_walk_end(&names); i++) {
                if (js_own_walk_name(&names, i) == JS_ATOM_NULL || JS_AtomGetKind(ctx, js_own_walk_name(&names, i)) != kind || foreach_property_is_index(ctx, js_own_walk_name(&names, i)))
                    continue;
                if (!only_enumerable || (js_own_walk_attributes(&names, i) & JS_PROP_ENUMERABLE))
                    foreach_property_atoms_add(ctx, list, js_own_walk_name(&names, i));
            }
        }
        return true;
    }
    JSPropertyEnum *found;
    uint32_t length;
    if (JS_GetOwnPropertyNames(ctx, &found, &length, object, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | (only_enumerable ? JS_GPN_ENUM_ONLY : 0)) < 0)
        return false;
    for (uint32_t i = 0; i < length; i++)
        if (!skips_indices || !foreach_property_is_index(ctx, found[i].atom))
            foreach_property_atoms_add(ctx, list, found[i].atom);
    JS_FreePropertyEnum(ctx, found, length);
    return true;
}

/// Gives the properties of one ordinary object. Reads all of them first, because `each` can run code that changes the
/// object. `has_hits` says if there was any, a private one counts too. False if an exception is pending.
static bool foreach_property_walk_quickly(ForeachPropertyWalk *walk, JSValueConst holder, bool *has_hits)
{
    JSContext *ctx = walk->ctx;
    LkRuntime *runtime = lk_runtime(ctx);
    JSObject *p = JS_VALUE_GET_OBJ(holder);
    bool is_own = p == JS_VALUE_GET_OBJ(walk->object);
    JSOwnWalk names = js_own_walk(p);
    uint32_t count = js_own_walk_end(&names), length = 0;
    ForeachPropertyFound *found = foreach_property_grow(NULL, count + 1, sizeof(*found));
    for (uint32_t i = 0; i < count; i++) {
        JSAtom atom = js_own_walk_name(&names, i);
        if (atom == JS_ATOM_NULL)
            continue;
        if (JS_AtomGetKind(ctx, atom) == JS_ATOM_KIND_PRIVATE) {
            *has_hits = true;
            continue;
        }
        if (atom == JS_ATOM_constructor || atom == JS_ATOM_Symbol_toStringTag || (!is_own && atom == walk->es_module))
            continue;
        if (!foreach_property_visit(walk, atom) || (is_own && !(js_own_walk_attributes(&names, i) & JS_PROP_ENUMERABLE)))
            continue;
        bool is_read_later = !is_own || (js_own_walk_attributes(&names, i) & JS_PROP_TMASK) != JS_PROP_NORMAL;
        found[length++] = (ForeachPropertyFound){
            .atom = JS_DupAtom(ctx, atom),
            .value = is_read_later ? JS_UNDEFINED : js_dup(js_own_walk_value(&names, i)),
            .is_read_later = is_read_later,
        };
    }
    bool goes_on = true;
    for (uint32_t i = 0; i < length; i++) {
        size_t mark = lk_scope_open(runtime);
        bool is_there = true;
        if (goes_on && found[i].is_read_later) {
            JSPropertyDescriptor property;
            int result = foreach_property_find(ctx, holder, found[i].atom, &property);
            if (result > 0) {
                found[i].value = foreach_property_read(ctx, holder, &property);
                js_free_desc(ctx, &property);
                if (JS_IsException(found[i].value))
                    result = -1;
            }
            is_there = result > 0;
            if (result < 0)
                goes_on = JSGlobalObject__clearExceptionExceptTermination(ctx);
        }
        if (goes_on && is_there) {
            *has_hits = true;
            goes_on = foreach_property_give(ctx, found[i].atom, found[i].value, walk->context, walk->each);
        } else {
            JS_FreeValue(ctx, found[i].value);
        }
        JS_FreeAtom(ctx, found[i].atom);
        lk_scope_close(runtime, mark);
    }
    free(found);
    return goes_on;
}

/// One property of the walk that reads everything through the object. False if an exception is pending.
static bool foreach_property_show(ForeachPropertyWalk *walk, JSAtom atom, bool is_own)
{
    JSContext *ctx = walk->ctx;
    if (atom == JS_ATOM_constructor || (walk->skips_indices && atom == JS_ATOM_length))
        return true;
    JSPropertyDescriptor property;
    int result = foreach_property_find(ctx, walk->object, atom, &property);
    if (result < 0)
        return JSGlobalObject__clearExceptionExceptTermination(ctx);
    if (!result)
        return true;
    bool is_enumerable = property.flags & JS_PROP_ENUMERABLE;
    bool is_shown = is_enumerable || (atom != JS_ATOM___proto__ && atom != JS_ATOM_Symbol_toStringTag && atom != walk->es_module);
    is_shown = is_shown && foreach_property_visit(walk, atom) && (is_enumerable || !is_own);
    bool goes_on = true;
    if (is_shown) {
        JSValue value = foreach_property_value(ctx, walk->object, &property, walk->calls_own_getters && is_own);
        goes_on = !JS_IsException(value) && foreach_property_give(ctx, atom, value, walk->context, walk->each);
    }
    js_free_desc(ctx, &property);
    return goes_on;
}

/// From `holder` up the chain. Takes `holder`.
static void foreach_property_walk_slowly(ForeachPropertyWalk *walk, JSValue holder, uint32_t prototypes)
{
    JSContext *ctx = walk->ctx;
    LkRuntime *runtime = lk_runtime(ctx);
    JSObject *object = JS_VALUE_GET_OBJ(walk->object);
    JSContext *realm = foreach_property_realm_of_global(ctx->rt, walk->object);
    bool is_other_global = realm && realm != ctx;
    while (JS_IsObject(holder)) {
        bool is_own = JS_VALUE_GET_OBJ(holder) == object;
        if ((!is_own && foreach_property_ends_walk(ctx, holder)) || prototypes++ >= FOREACH_PROPERTY_PROTOTYPES)
            break;
        ForeachPropertyAtoms names = { 0 };
        bool goes_on = foreach_property_list(ctx, &names, holder, is_other_global, walk->skips_indices);
        for (uint32_t i = 0; goes_on && i < names.length; i++) {
            size_t mark = lk_scope_open(runtime);
            goes_on = foreach_property_show(walk, names.atoms[i], is_own);
            lk_scope_close(runtime, mark);
        }
        foreach_property_atoms_free(ctx, &names);
        if (!goes_on || walk->skips_indices || is_other_global || JS_IsFunction(ctx, holder))
            break;
        JSValue prototype = JS_GetPrototype(ctx, holder);
        JS_FreeValue(ctx, holder);
        holder = prototype;
    }
    JS_FreeValue(ctx, holder);
}

static void foreach_property_walk_chain(ForeachPropertyWalk *walk)
{
    JSContext *ctx = walk->ctx;
    JSValue holder = js_dup(walk->object);
    uint32_t prototypes = 0;
    bool is_quick = !walk->skips_indices && foreach_property_is_quick(ctx, holder);
    if (is_quick && foreach_property_is_bare(holder)) {
        is_quick = false;
        JSValue prototype = JS_GetPrototype(ctx, holder);
        if (!JS_IsNull(prototype)) {
            JS_FreeValue(ctx, holder);
            if (JS_IsException(prototype))
                return;
            holder = prototype;
            is_quick = foreach_property_is_quick(ctx, holder);
            prototypes = 1;
        }
    }
    while (is_quick) {
        bool has_hits = false;
        bool goes_on = foreach_property_walk_quickly(walk, holder, &has_hits);
        if (goes_on && !has_hits)
            break;
        JSValue prototype = goes_on && prototypes++ < FOREACH_PROPERTY_PROTOTYPES ? JS_GetPrototype(ctx, holder) : JS_NULL;
        JS_FreeValue(ctx, holder);
        holder = prototype;
        if (!JS_IsObject(holder))
            return;
        if (foreach_property_ends_walk(ctx, holder)) {
            JS_FreeValue(ctx, holder);
            return;
        }
        is_quick = foreach_property_is_quick(ctx, holder);
    }
    foreach_property_walk_slowly(walk, holder, prototypes);
}

static void foreach_property_run(JSContext *ctx, LkValue value, void *context, ForeachPropertyEach *each, bool skips_indices, bool calls_own_getters)
{
    JSValueConst object = lk_decode(value);
    if (!JS_IsObject(object))
        return;
    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return;
    }
    ForeachPropertyWalk walk = {
        .ctx = ctx,
        .object = object,
        .context = context,
        .each = each,
        .skips_indices = skips_indices,
        .calls_own_getters = calls_own_getters,
        .es_module = JS_NewAtom(ctx, "__esModule"),
    };
    if (walk.es_module != JS_ATOM_NULL)
        foreach_property_walk_chain(&walk);
    JS_FreeAtom(ctx, walk.es_module);
    foreach_property_atoms_free(ctx, &walk.visited);
    free(walk.slots);
}

void JSC__JSValue__forEachProperty(LkValue value, JSContext *ctx, void *context, ForeachPropertyEach *each)
{
    foreach_property_run(ctx, value, context, each, false, false);
}

void JSC__JSValue__forEachPropertyNonIndexed(LkValue value, JSContext *ctx, void *context, ForeachPropertyEach *each)
{
    foreach_property_run(ctx, value, context, each, true, false);
}

void JSC__JSValue__forEachPropertyCallingOwnGetters(LkValue value, JSContext *ctx, void *context, ForeachPropertyEach *each)
{
    foreach_property_run(ctx, value, context, each, false, true);
}

/// The unit of UTF-16 at `i`. `WTF::codePointCompare` compares these, in spite of its name.
static uint32_t foreach_property_unit(const LkStringView *view, size_t i)
{
    return view->is_16_bit ? ((const uint16_t *)view->characters)[i] : ((const uint8_t *)view->characters)[i];
}

static int foreach_property_compare(const void *left, const void *right)
{
    const ForeachPropertyName *a = left, *b = right;
    size_t shared = a->view.length < b->view.length ? a->view.length : b->view.length;
    for (size_t i = 0; i < shared; i++) {
        uint32_t x = foreach_property_unit(&a->view, i), y = foreach_property_unit(&b->view, i);
        if (x != y)
            return x < y ? -1 : 1;
    }
    if (a->view.length != b->view.length)
        return a->view.length < b->view.length ? -1 : 1;
    return a->index < b->index ? -1 : 1;
}

/// Properties that JavaScriptCore answers from the class of an object and not from its structure.
static bool foreach_property_is_of_class(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    const JSObject *p = JS_VALUE_GET_OBJ(object);
    switch (js_class_of(p)) {
    case JS_CLASS_ARRAY:
    case JS_CLASS_STRING:
        return atom == JS_ATOM_length;
    case JS_CLASS_REGEXP:
        return atom == JS_ATOM_lastIndex;
    case JS_CLASS_ARGUMENTS:
    case JS_CLASS_MAPPED_ARGUMENTS:
        return atom == JS_ATOM_length || atom == JS_ATOM_callee || atom == JS_ATOM_Symbol_iterator;
    case JS_CLASS_ERROR:
        return atom == JS_ATOM_stack;
    }
    return JS_IsFunction(ctx, object) && (atom == JS_ATOM_length || atom == JS_ATOM_name || atom == JS_ATOM_prototype);
}

/// Own properties, sorted by the UTF-16 units of their names. `with_hidden` adds those that are not enumerable, and
/// leaves out what only the class of the object knows: older versions of `bun:test` printed that. No trap runs for it,
/// a proxy and a module namespace show nothing, and the indices of a typed array or a `String` object are not listed.
static void foreach_property_run_sorted(JSContext *ctx, LkValue value, void *context, ForeachPropertyEach *each, bool calls_getters, bool with_hidden)
{
    JSValueConst object = lk_decode(value);
    if (!JS_IsObject(object))
        return;
    JSClassID class_id = js_class_of(JS_VALUE_GET_OBJ(object));
    if (with_hidden && (class_id == JS_CLASS_PROXY || class_id == JS_CLASS_MODULE_NS || class_id == JS_CLASS_DEFERRED_MODULE_NS || lk_module_live_is(object)))
        return;
    bool skips_indices = with_hidden && (class_id == JS_CLASS_STRING || is_typed_array(class_id));
    LkRuntime *runtime = lk_runtime(ctx);
    ForeachPropertyAtoms list = { 0 };
    if (!foreach_property_list(ctx, &list, object, !with_hidden, skips_indices))
        return;
    ForeachPropertyName *names = foreach_property_grow(NULL, list.length + 1, sizeof(*names));
    uint32_t length = 0;
    bool goes_on = true;
    for (uint32_t i = 0; goes_on && i < list.length; i++) {
        JSAtom atom = list.atoms[i];
        if (atom == JS_ATOM_constructor || (with_hidden && foreach_property_is_of_class(ctx, object, atom)))
            continue;
        ForeachPropertyName *name = &names[length];
        *name = (ForeachPropertyName){ .atom = atom, .text = JS_AtomToString(ctx, atom), .index = i };
        goes_on = !JS_IsException(name->text) && lk_view(ctx, name->text, &name->view);
        length++;
    }
    if (goes_on)
        qsort(names, length, sizeof(*names), foreach_property_compare);
    for (uint32_t i = 0; i < length; i++) {
        size_t mark = lk_scope_open(runtime);
        JSAtom atom = names[i].atom;
        JSPropertyDescriptor property;
        int found = goes_on ? foreach_property_find(ctx, object, atom, &property) : 0;
        if (found < 0)
            goes_on = JSGlobalObject__clearExceptionExceptTermination(ctx);
        if (found > 0) {
            if ((property.flags & JS_PROP_ENUMERABLE) || (atom != JS_ATOM___proto__ && atom != JS_ATOM_Symbol_toStringTag)) {
                JSValue shown = foreach_property_value(ctx, object, &property, calls_getters);
                goes_on = !JS_IsException(shown) && foreach_property_give(ctx, atom, shown, context, each);
            }
            js_free_desc(ctx, &property);
        }
        lk_scope_close(runtime, mark);
        JS_FreeValue(ctx, names[i].text);
    }
    free(names);
    foreach_property_atoms_free(ctx, &list);
}

void JSC__JSValue__forEachPropertyOrdered(LkValue value, JSContext *ctx, void *context, ForeachPropertyEach *each)
{
    foreach_property_run_sorted(ctx, value, context, each, false, false);
}

/// True if `JSC__JSValue__forEachPropertyOrderedWithNonEnumerable` is sure to visit the same properties.
bool JSC__JSValue__forEachPropertyOrderedCallingGetters(LkValue value, JSContext *ctx, void *context, ForeachPropertyEach *each)
{
    JSValueConst object = lk_decode(value);
    bool has_only_visible_values = JS_IsObject(object) && foreach_property_is_quick(ctx, object);
    if (has_only_visible_values) {
        JSOwnWalk names = js_own_walk(JS_VALUE_GET_OBJ(object));
        for (int i = 0; i < js_own_walk_end(&names); i++)
            if (js_own_walk_name(&names, i) != JS_ATOM_NULL && !(js_own_walk_attributes(&names, i) & JS_PROP_ENUMERABLE))
                has_only_visible_values = false;
    }
    foreach_property_run_sorted(ctx, value, context, each, true, false);
    return has_only_visible_values;
}

void JSC__JSValue__forEachPropertyOrderedWithNonEnumerable(LkValue value, JSContext *ctx, void *context, ForeachPropertyEach *each)
{
    foreach_property_run_sorted(ctx, value, context, each, false, true);
}

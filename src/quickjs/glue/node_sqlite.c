#include "../lokma.h"

bool Bun__NodeSqlite__getLimit(JSContext *ctx, LkValue database, int id, int *out);
bool Bun__NodeSqlite__setLimit(JSContext *ctx, LkValue database, int id, LkValue value);

/// The names of `db.limits`, at the index that is their `SQLITE_LIMIT_*`.
static const char *const node_sqlite_limits[] = {
    "length",
    "sqlLength",
    "column",
    "exprDepth",
    "compoundSelect",
    "vdbeOp",
    "functionArg",
    "attach",
    "likePatternLength",
    "variableNumber",
    "triggerDepth",
};

typedef struct NodeSqliteClasses {
    JSClassID limits;
} NodeSqliteClasses;

static const LkStateOps node_sqlite_classes_ops = {
    .size = sizeof(NodeSqliteClasses),
};

/// `-1` for any other name, also for one that goes on after a NUL.
static int node_sqlite_limit_of(JSContext *ctx, JSAtom atom)
{
    if (__JS_AtomIsTaggedInt(atom) || JS_AtomGetKind(ctx, atom) != JS_ATOM_KIND_STRING)
        return -1;
    char text[24];
    const char *name = JS_AtomGetStr(ctx, text, sizeof(text), atom);
    if (strlen(name) != js_text_length(js_name_text(ctx, atom)))
        return -1;
    for (size_t id = 0; id < countof(node_sqlite_limits); id++)
        if (strcmp(name, node_sqlite_limits[id]) == 0)
            return (int)id;
    return -1;
}

/// The `DatabaseSync` whose limits the object shows.
static JSValue *node_sqlite_database_of(JSValueConst object)
{
    JSClassID id;
    return JS_GetAnyOpaque(object, &id);
}

/// A limit is a writable and enumerable property that cannot be deleted. Its value is read at each look, and that
/// throws once the database is closed.
static int node_sqlite_get_own_property(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom atom)
{
    int id = node_sqlite_limit_of(ctx, atom);
    if (id < 0)
        return 0;
    if (!desc)
        return 1;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    int current = 0;
    bool read = Bun__NodeSqlite__getLimit(ctx, lk_peek(*node_sqlite_database_of(object)), id, &current);
    lk_scope_close(runtime, mark);
    if (!read)
        return -1;
    *desc = (JSPropertyDescriptor){
        .flags = JS_PROP_WRITABLE | JS_PROP_ENUMERABLE,
        .value = JS_NewInt32(ctx, current),
        .getter = JS_UNDEFINED,
        .setter = JS_UNDEFINED,
    };
    return 1;
}

static int node_sqlite_get_own_property_names(JSContext *ctx, JSPropertyEnum **properties, uint32_t *count, JSValueConst object)
{
    JSPropertyEnum *table = js_mallocz(ctx, sizeof(*table) * countof(node_sqlite_limits));
    if (!table)
        return -1;
    for (size_t id = 0; id < countof(node_sqlite_limits); id++) {
        table[id].atom = JS_NewAtom(ctx, node_sqlite_limits[id]);
        if (table[id].atom == JS_ATOM_NULL) {
            js_free_prop_enum(ctx, table, id);
            return -1;
        }
        table[id].is_enumerable = true;
    }
    *properties = table;
    *count = countof(node_sqlite_limits);
    return 0;
}

static int node_sqlite_delete_property(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    return node_sqlite_limit_of(ctx, atom) < 0;
}

/// An assignment arrives here with a value. A limit keeps its attributes, whatever is asked.
static int node_sqlite_define_own_property(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value,
    JSValueConst getter, JSValueConst setter, int flags)
{
    int id = node_sqlite_limit_of(ctx, atom);
    if (id < 0)
        return JS_DefineProperty(ctx, object, atom, value, getter, setter, flags | JS_PROP_NO_EXOTIC);
    if (!(flags & JS_PROP_HAS_VALUE))
        return 1;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    bool written = Bun__NodeSqlite__setLimit(ctx, lk_peek(*node_sqlite_database_of(object)), id, lk_peek(value));
    lk_scope_close(runtime, mark);
    return written ? 1 : -1;
}

static const JSClassExoticMethods node_sqlite_limits_methods = {
    .get_own_property = node_sqlite_get_own_property,
    .get_own_property_names = node_sqlite_get_own_property_names,
    .delete_property = node_sqlite_delete_property,
    .define_own_property = node_sqlite_define_own_property,
};

static void node_sqlite_limits_finalizer(JSRuntime *rt, JSValueConst object)
{
    JSValue *database = node_sqlite_database_of(object);
    if (!database)
        return;
    JS_FreeValueRT(rt, *database);
    js_free_rt(rt, database);
}

static void node_sqlite_limits_mark(JSRuntime *rt, JSValueConst object, JS_MarkFunc *mark)
{
    JSValue *database = node_sqlite_database_of(object);
    if (database)
        JS_MarkValue(rt, *database, mark);
}

static JSClassID node_sqlite_limits_class(JSRuntime *rt)
{
    NodeSqliteClasses *classes = lk_runtime_state(rt, LK_UNIT_NODE_SQLITE, &node_sqlite_classes_ops);
    if (classes->limits)
        return classes->limits;
    JS_NewClassID(rt, &classes->limits);
    JSClassDef definition = {
        .class_name = "DatabaseSyncLimits",
        .finalizer = node_sqlite_limits_finalizer,
        .gc_mark = node_sqlite_limits_mark,
        .exotic = (JSClassExoticMethods *)&node_sqlite_limits_methods,
    };
    if (JS_NewClass(rt, classes->limits, &definition) < 0)
        abort();
    return classes->limits;
}

/// `db.limits`. Its prototype is an empty object of its own, as Node has it.
LkValue Bun__NodeSqlite__createLimits(JSContext *ctx, LkValue database)
{
    JSClassID id = node_sqlite_limits_class(JS_GetRuntime(ctx));
    JSValue prototype = JS_GetClassProto(ctx, id);
    if (JS_IsNull(prototype)) {
        prototype = JS_NewObject(ctx);
        if (JS_IsException(prototype))
            return LK_EMPTY;
        JS_SetClassProto(ctx, id, js_dup(prototype));
    }
    JSValue object = JS_NewObjectProtoClass(ctx, prototype, id);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(object))
        return LK_EMPTY;
    JSValue *held = js_malloc(ctx, sizeof(*held));
    if (!held) {
        JS_FreeValue(ctx, object);
        return LK_EMPTY;
    }
    *held = lk_dup(database);
    JS_SetOpaque(object, held);
    return lk_own(ctx, object);
}

/// The `[Symbol.dispose]` that a generated class defines is not enumerable, that of `node:sqlite` is.
static bool node_sqlite_show_dispose(JSContext *ctx, LkValue prototype)
{
    return JS_DefineProperty(ctx, lk_decode(prototype), JS_ATOM_Symbol_dispose, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED,
               JS_PROP_HAS_ENUMERABLE | JS_PROP_ENUMERABLE)
        >= 0;
}

/// What a generated class cannot say. The prototype of the iterator of a `StatementSync` inherits from
/// `%IteratorPrototype%` and has `next` and `return` alone. Neither it nor that of `Session` has a
/// `Symbol.toStringTag`.
bool Bun__NodeSqlite__fixPrototypes(JSContext *ctx, LkValue iterator, LkValue session, LkValue database, LkValue statement)
{
    JSValueConst prototype = lk_decode(iterator);
    return JS_SetPrototype(ctx, prototype, ctx->class_proto[JS_CLASS_ITERATOR]) >= 0
        && JS_DeleteProperty(ctx, prototype, JS_ATOM_Symbol_toStringTag, JS_PROP_THROW) >= 0
        && JS_DeleteProperty(ctx, prototype, JS_ATOM_constructor, JS_PROP_THROW) >= 0
        && JS_DeleteProperty(ctx, lk_decode(session), JS_ATOM_Symbol_toStringTag, JS_PROP_THROW) >= 0
        && node_sqlite_show_dispose(ctx, session) && node_sqlite_show_dispose(ctx, database)
        && node_sqlite_show_dispose(ctx, statement);
}

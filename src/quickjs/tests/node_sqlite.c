#include "harness.h"
#include "../glue/node_sqlite.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static int limits[countof(node_sqlite_limits)];
static bool closed;
static int databases_seen;

bool Bun__NodeSqlite__getLimit(JSContext *context, LkValue database, int id, int *out)
{
    if (closed) {
        JS_ThrowTypeError(context, "database is not open");
        return false;
    }
    databases_seen += JS_IsObject(lk_decode(database));
    *out = limits[id];
    return true;
}

bool Bun__NodeSqlite__setLimit(JSContext *context, LkValue database, int id, LkValue value)
{
    if (closed) {
        JS_ThrowTypeError(context, "database is not open");
        return false;
    }
    JSValueConst given = lk_decode(value);
    if (!JS_IsNumber(given)) {
        JS_ThrowRangeError(context, "not a number");
        return false;
    }
    return JS_ToInt32(context, &limits[id], given) == 0;
}

static void reset(void)
{
    closed = false;
    for (size_t i = 0; i < countof(node_sqlite_limits); i++)
        limits[i] = (int)(i + 1) * 10;
    LkValue database = js("({ name: 'database' })");
    give("limits", Bun__NodeSqlite__createLimits(ctx, database));
}

static void reads_the_limits(void)
{
    reset();
    CHECK(holds("limits.length === 10 && limits.triggerDepth === 110"));
    CHECK(databases_seen > 0);
    CHECK(holds("Object.keys(limits).join() === 'length,sqlLength,column,exprDepth,compoundSelect,vdbeOp,functionArg,attach,likePatternLength,variableNumber,triggerDepth'"));
    CHECK(holds("const d = Object.getOwnPropertyDescriptor(limits, 'column'); d.value === 30 && d.writable && d.enumerable && !d.configurable"));
    CHECK(holds("'attach' in limits && Object.hasOwn(limits, 'attach') && !('other' in limits)"));
    CHECK(holds("({ ...limits }).vdbeOp === 60"));
    CHECK(holds("const p = Object.getPrototypeOf(limits); p !== Object.prototype && Object.getPrototypeOf(p) === Object.prototype && Object.keys(p).length === 0"));
    js("limits = undefined");
}

static void writes_the_limits(void)
{
    reset();
    CHECK(holds("(limits.column = 7) === 7 && limits.column === 7"));
    CHECK(holds("Reflect.set(limits, 'attach', 3) && limits.attach === 3"));
    CHECK(holds("Object.defineProperty(limits, 'length', { value: 4 }), limits.length === 4"));
    CHECK(holds("!Reflect.deleteProperty(limits, 'length') && limits.length === 4"));
    CHECK(holds("Object.defineProperty(limits, 'length', { enumerable: false }), limits.length === 4"));
    js("limits.column = 'seven'");
    CHECK(threw("RangeError"));
    CHECK(holds("limits.column === 7"));
    js("limits = undefined");
}

static void keeps_other_properties(void)
{
    reset();
    CHECK(holds("limits.mine = 1, limits.mine === 1 && Object.keys(limits)[0] === 'mine' && delete limits.mine && limits.mine === undefined"));
    CHECK(holds("const key = Symbol('length'); limits[key] = 2, limits[key] === 2 && limits.length === 10"));
    CHECK(holds("limits[0] = 3, limits[0] === 3"));
    CHECK(holds("limits['column\\0more'] = 7, limits['column\\0more'] === 7 && limits.column === 30"));
    CHECK(holds("!('length\\0' in limits) && !('length\u0131' in limits)"));
    js("limits = undefined");
}

static void throws_once_the_database_is_closed(void)
{
    reset();
    closed = true;
    js("limits.length");
    CHECK(threw("TypeError"));
    js("limits.length = 1");
    CHECK(threw("TypeError"));
    js("Object.keys(limits)");
    CHECK(threw("TypeError"));
    CHECK(holds("'length' in limits"));
    js("limits = undefined");
}

static void is_collected_with_its_database(void)
{
    reset();
    js("globalThis.ring = { limits }; limits = undefined");
    LkValue ring = js("ring");
    js("ring = undefined");
    give("limits", Bun__NodeSqlite__createLimits(ctx, ring));
    js("limits = undefined");
    collect();
    CHECK(true);
}

static void fixes_the_prototypes(void)
{
    LkValue iterator = js("globalThis.iterator = { constructor: 1, next() {}, [Symbol.toStringTag]: 'StatementSyncIterator' }");
    LkValue session = js("globalThis.session = { close() {}, [Symbol.toStringTag]: 'Session' }");
    js("for (const each of [session, globalThis.database = {}, globalThis.statement = {}]) Object.defineProperty(each, Symbol.dispose, { configurable: true, writable: true, value() {} })");
    CHECK(Bun__NodeSqlite__fixPrototypes(ctx, iterator, session, js("database"), js("statement")));
    CHECK(holds("Object.getPrototypeOf(iterator) === Object.getPrototypeOf(Object.getPrototypeOf([][Symbol.iterator]()))"));
    CHECK(holds("Reflect.ownKeys(iterator).join() === 'next' && Reflect.ownKeys(session).length === 2"));
    CHECK(holds("[session, database, statement].every(each => { const d = Object.getOwnPropertyDescriptor(each, Symbol.dispose); return d.enumerable && d.writable && d.configurable && typeof d.value === 'function' })"));
    js("iterator = session = database = statement = undefined");
}

int main(void)
{
    static const LkTest tests[] = {
        { "reads the limits", reads_the_limits },
        { "writes the limits", writes_the_limits },
        { "keeps other properties", keeps_other_properties },
        { "throws once the database is closed", throws_once_the_database_is_closed },
        { "is collected with its database", is_collected_with_its_database },
        { "fixes the prototypes", fixes_the_prototypes },
    };
    return run_tests(tests, countof(tests), NULL);
}

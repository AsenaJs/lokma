#include "harness.h"
#include "../glue/sql.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

int32_t lk_builtin_module_id(const char *name, size_t length)
{
    return length == 19 && !memcmp(name, "internal:sql/errors", 19) ? 3 : -1;
}

LkValue lk_builtin_module(JSContext *context, uint32_t id)
{
    return id == 3 ? js("globalThis.sqlErrors ??= { PostgresError: class PostgresError extends Error {}, MySQLError: class MySQLError extends Error {} }") : LK_EMPTY;
}

static int stacks_given;

void lk_error_give_empty_stack(JSContext *context, JSValueConst error)
{
    stacks_given++;
}

static EncodedSlice latin1(const char *text)
{
    return (EncodedSlice){ (const unsigned char *)text, strlen(text) };
}

static void puts_a_property_that_stays(void)
{
    LkValue object = js("({})");
    EncodedSlice name = latin1("code");
    Bun__JSValue__putPermanent(object, ctx, &name, js("'SQLITE_ERROR'"));
    give("error", object);
    CHECK(holds("error.code === 'SQLITE_ERROR'"));
    CHECK(holds("Object.keys(error).join() === 'code'"));
    CHECK(holds("const d = Object.getOwnPropertyDescriptor(error, 'code'); d.enumerable && !d.writable && !d.configurable"));
    CHECK(holds("!Reflect.deleteProperty(error, 'code') && error.code === 'SQLITE_ERROR'"));
    js("error = undefined");
}

static void takes_no_setter_of_the_prototype(void)
{
    js("globalThis.seen = 0; Object.defineProperty(Object.prototype, 'errno', { configurable: true, set() { seen++ } })");
    LkValue object = js("({})");
    EncodedSlice name = latin1("errno");
    Bun__JSValue__putPermanent(object, ctx, &name, js("21"));
    give("error", object);
    CHECK(holds("seen === 0 && error.errno === 21"));
    js("delete Object.prototype.errno; error = undefined");
}

static void reads_a_name_of_16_bit_units(void)
{
    static const uint16_t units[] = { 'b', 'y', 't', 'e' };
    EncodedSlice name = { (const unsigned char *)((uintptr_t)units | LK_SLICE_UTF16), 4 };
    LkValue object = js("({})");
    Bun__JSValue__putPermanent(object, ctx, &name, js("({ kept: true })"));
    collect();
    give("error", object);
    CHECK(holds("error.byte.kept"));
    js("error = undefined");
}

static void makes_the_errors_of_the_clients(void)
{
    static const uint8_t message[] = { 'b', 'a', 'd', ' ', 0xc3, 0xa9 };
    int before = stacks_given;
    give("error", Bun__SQLError__create(ctx, 0, message, sizeof(message)));
    CHECK(holds("error instanceof sqlErrors.PostgresError && error.message === 'bad \\u00e9'"));
    CHECK(holds("Object.keys(error).join() === 'name' && error.name === 'PostgresError'"));
    give("error", Bun__SQLError__create(ctx, 1, message, 0));
    CHECK(holds("error instanceof sqlErrors.MySQLError && error.message === '' && error.name === 'MySQLError'"));
    CHECK(stacks_given == before + 2);
    js("error = undefined; sqlErrors = undefined");
}

RUN_TESTS({ "puts a property that stays", puts_a_property_that_stays },
    { "takes no setter of the prototype", takes_no_setter_of_the_prototype },
    { "reads a name of 16-bit units", reads_a_name_of_16_bit_units },
    { "makes the errors of the clients", makes_the_errors_of_the_clients })

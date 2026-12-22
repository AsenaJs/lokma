#include "harness.h"
#include "../glue/sql.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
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

RUN_TESTS({ "puts a property that stays", puts_a_property_that_stays },
    { "takes no setter of the prototype", takes_no_setter_of_the_prototype },
    { "reads a name of 16-bit units", reads_a_name_of_16_bit_units })

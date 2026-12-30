#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void a_name_is_its_entry_where_nothing_is_shared(void)
{
    CHECK(holds("Object.keys({ length: 1 })[0] === 'length'"));
}

#ifdef LOKMA_SHARES_NAMES
/// The names of this program stand in its bytecode by their numbers, so a runtime that reads it has made no copy of them, and the address
/// by which a read remembers `lastIndex` is that of the shared text. Each round brings objects of new shapes to the same read, until the
/// machine code asks in C where the name is.
static const char keyed[] =
    "function get(o) { return o.lastIndex }\n"
    "function make(tag, n) { const l = []; for (let i = 0; i < n; i++) { const o = {}; for (let k = 0; k <= i; k++) o[tag + k] = k; o.lastIndex = 1; l.push(o) } return l }\n"
    "let sum = 0;\n"
    "for (let round = 0; round < 12; round++) { const kinds = make('p' + round, 1 + round % 12); for (let i = 0; i < 3000; i++) sum += get(kinds[i % kinds.length]) }\n"
    "sum";

static void a_name_from_bytecode_is_found_by_the_second_compiler(void)
{
    JSRuntime *writer = JS_NewRuntime();
    JSContext *from = JS_NewContext(writer);
    JSValue function = JS_Eval(from, keyed, sizeof(keyed) - 1, "keyed.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    size_t length = 0;
    CHECK(!JS_IsException(function));
    uint8_t *written = JS_WriteObject(from, &length, function, JS_WRITE_OBJ_BYTECODE);
    CHECK(written != NULL);
    JSRuntime *reader = JS_NewRuntimeWithSharedNames(NULL, NULL);
    JSContext *into = JS_NewContext(reader);
#ifdef LOKMA_JIT
    bool was_on = j2_is_on;
    int runs_before = j2_runs_before;
    j2_is_on = J2_IS_BUILT;
    j2_runs_before = 2;
#endif
    JSValue read = JS_ReadObject(into, written, length, JS_READ_OBJ_BYTECODE);
    CHECK(!JS_IsException(read));
    JSValue sum = JS_EvalFunction(into, read);
    int32_t got = 0;
    CHECK(!JS_IsException(sum) && !JS_ToInt32(into, &got, sum) && got == 12 * 3000);
#ifdef LOKMA_JIT
    j2_is_on = was_on;
    j2_runs_before = runs_before;
#endif
    JS_FreeValue(into, sum);
    JS_FreeContext(into);
    JS_FreeRuntime(reader);
    js_free(from, written);
    JS_FreeValue(from, function);
    JS_FreeContext(from);
    JS_FreeRuntime(writer);
}
#endif

RUN_TESTS(
#ifdef LOKMA_SHARES_NAMES
    { "a name from bytecode is found by the second compiler", a_name_from_bytecode_is_found_by_the_second_compiler },
#endif
    { "a name is its entry where nothing is shared", a_name_is_its_entry_where_nothing_is_shared })

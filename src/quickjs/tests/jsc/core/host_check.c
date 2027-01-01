#include <poll.h>
#include "engine/quickjs.c"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "host_check.c:%d: %s\n", __LINE__, #x); exit(1); } } while (0)
#include "timers.h"
#include "async_result.h"
#include "memory_io.h"
static char Test262_said[256];
static void *Host_self;
#include "host_print.h"

static void evaluate(JSContext *ctx, const char *source)
{
    JSValue result = JS_Eval(ctx, source, strlen(source), "timers.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(result));
    JS_FreeValue(ctx, result);
}

static void completion(const char *said, const char *expected)
{
    char *answer = NULL;
    size_t size = 0;
    FILE *to = open_memstream(&answer, &size);
    CHECK(to);
    Test262_asyncResult(to, said);
    CHECK(!fclose(to));
    CHECK(!strcmp(answer, expected));
    free(answer);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    MemoryRow rows[] = { { "a", 1, 5 }, { "b", 2, 5 }, { 0 }, { "c", 1, SIZE_MAX } };
    CHECK(!Memory_larger(rows, rows) && !Memory_larger(rows, rows + 1));
    qsort(rows, 4, sizeof *rows, Memory_larger);
    CHECK(rows[0].bytes == SIZE_MAX && rows[1].bytes == 5 && rows[2].bytes == 5 && !rows[3].bytes);
    size_t length;
    CHECK(!Memory_read(".", &length));
    completion("ok", "async failure: ok");
    completion("", "async failure: $DONE was not called");
    completion("Test262:AsyncTestComplete", "ok");
    JSRuntime *rt = JS_NewRuntime();
    CHECK(rt);
    JSContext *ctx = JS_NewContext(rt), *other = NULL;
    CHECK(ctx);
    JSValue global = JS_GetGlobalObject(ctx);
    CHECK(JS_SetPropertyStr(ctx, global, "schedule", JS_NewCFunction(ctx, Memory_setTimeout, "schedule", 2)) > 0);
    CHECK(JS_SetPropertyStr(ctx, global, "print", JS_NewCFunction(ctx, Test262_print, "print", 1)) > 0);
    JS_FreeValue(ctx, global);
    evaluate(ctx, "print(); print('before'); try { print({ toString() { throw 42 } }); throw 0 } catch (e) { if (e !== 42) throw e }");
    CHECK(!strcmp(Test262_said, "before"));
    JS_SetModuleLoaderFunc2(rt, NULL, Memory_load, NULL, NULL);
    const char *source = "import { value } from './dep.js'; globalThis.loaded = value";
    JSValue module = JS_Eval(ctx, source, strlen(source), argv[1], JS_EVAL_TYPE_MODULE);
    CHECK(!JS_IsException(module));
    JS_FreeValue(ctx, module);
    JS_RunGC(rt);
    evaluate(ctx, "if (loaded !== 42) throw Error('module')");
    evaluate(ctx, "var order = ''; schedule(() => { order += 'a'; Promise.resolve().then(() => order += 'b'); schedule(() => order += 'c', 1) }, 0);");
    evaluate(ctx, "if (order) throw Error('synchronous timer')");
    JS_RunGC(rt);
    CHECK(!Memory_drain(ctx, &other));
    evaluate(ctx, "if (order !== 'abc') throw Error(order)");
    evaluate(ctx, "schedule(() => { throw 37 })");
    CHECK(Memory_drain(ctx, &other) < 0 && other == ctx);
    JSValue error = JS_GetException(ctx);
    int32_t value;
    CHECK(!JS_ToInt32(ctx, &value, error) && value == 37);
    JS_FreeValue(ctx, error);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return 0;
}

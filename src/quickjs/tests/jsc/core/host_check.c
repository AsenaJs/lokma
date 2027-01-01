#include <poll.h>
#include "engine/quickjs.c"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "host_check.c:%d: %s\n", __LINE__, #x); exit(1); } } while (0)
#include "timers.h"
#include "async_result.h"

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

int main(void)
{
    completion("ok", "async failure: ok");
    completion("", "async failure: $DONE was not called");
    completion("Test262:AsyncTestComplete", "ok");
    JSRuntime *rt = JS_NewRuntime();
    CHECK(rt);
    JSContext *ctx = JS_NewContext(rt), *other = NULL;
    CHECK(ctx);
    JSValue global = JS_GetGlobalObject(ctx);
    CHECK(JS_SetPropertyStr(ctx, global, "schedule", JS_NewCFunction(ctx, Memory_setTimeout, "schedule", 2)) > 0);
    JS_FreeValue(ctx, global);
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

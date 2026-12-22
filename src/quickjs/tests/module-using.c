#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// Evaluates `source` as a module and compares what it wrote into `log`.
static bool logs(const char *source, const char *expected)
{
    static int made;
    char name[32];
    snprintf(name, sizeof(name), "using-%d.mjs", made++);
    give("expected", lk_own(ctx, JS_NewString(ctx, expected)));
    js("globalThis.log = [];"
       "globalThis.disposable = name => ({ name, [Symbol.dispose]() { log.push('dispose ' + name) } });"
       "globalThis.asynchronous = name => ({ name, async [Symbol.asyncDispose]() { await null; log.push('dispose ' + name) } });");
    JSValue promise = JS_Eval(ctx, source, strlen(source), name, JS_EVAL_TYPE_MODULE);
    if (JS_IsException(promise)) {
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        printf("     threw: %s\n", text ? text : "?");
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, error);
        return false;
    }
    jobs();
    if (JS_PromiseState(ctx, promise) == JS_PROMISE_REJECTED) {
        JSValue reason = JS_PromiseResult(ctx, promise);
        give("reason", lk_peek(reason));
        js("log.push('rejected ' + reason.constructor.name)");
        JS_FreeValue(ctx, reason);
    }
    JS_FreeValue(ctx, promise);
    if (holds("log.join() === expected"))
        return true;
    const char *seen = JS_ToCString(ctx, lk_decode(js("log.join()")));
    printf("     %s\n", seen);
    JS_FreeCString(ctx, seen);
    return false;
}

static void function_declarations_see_it(void)
{
    CHECK(logs("using a = disposable('a'); function read() { return a.name } log.push(read())", "a,dispose a"));
    CHECK(logs("log.push(1); using a = disposable('a'); log.push(read()); function read() { return a.name }", "1,a,dispose a"));
    CHECK(logs("using a = disposable('a'), b = disposable('b'); function read() { return a.name + b.name } log.push(read())",
        "ab,dispose b,dispose a"));
    CHECK(logs("using a = disposable('a'); async function read() { return a.name } log.push(await read())", "a,dispose a"));
    CHECK(logs("using a = disposable('a'); function* read() { yield a.name } log.push(...read())", "a,dispose a"));
    CHECK(logs("await using a = asynchronous('a'); function read() { return a.name } log.push(read())", "a,dispose a"));
    CHECK(logs("using a = disposable('a'); function read() { return a.name } schedule(); log.push(read());"
               "function schedule() { Promise.resolve().then(() => log.push('later ' + read())) }",
        "a,dispose a,later a"));
}

static void it_stays_a_constant(void)
{
    CHECK(logs("try { read() } catch (error) { log.push(error.constructor.name) } using a = disposable('a'); function read() { return a.name }",
        "ReferenceError,dispose a"));
    CHECK(logs("using a = disposable('a'); function write() { a = 1 }"
               "try { write() } catch (error) { log.push(error.constructor.name) } try { a = 2 } catch (error) { log.push(error.constructor.name) }",
        "TypeError,TypeError,dispose a"));
    CHECK(logs("using a = null, b = undefined; function read() { return [a, b].map(String).join(' ') } log.push(read())", "null undefined"));
}

static void it_is_disposed_as_before(void)
{
    CHECK(logs("using a = disposable('a'); using b = disposable('b'); log.push('body')", "body,dispose b,dispose a"));
    CHECK(logs("using a = disposable('a'); function read() {} throw new RangeError('body')", "dispose a,rejected RangeError"));
    CHECK(logs("using a = disposable('a'); using b = 1; function read() {}", "dispose a,rejected TypeError"));
    CHECK(logs("await using a = asynchronous('a'); using b = disposable('b'); log.push('body')", "body,dispose b,dispose a"));
    CHECK(logs("{ using a = disposable('a'); function read() { return a.name } log.push(read()) } log.push('after')", "a,dispose a,after"));
    CHECK(logs("for (using a of [disposable('a')]) { function read() { return a.name } log.push(read()) }", "a,dispose a"));
}

RUN_TESTS(
    { "function declarations see it", function_declarations_see_it },
    { "it stays a constant", it_stays_a_constant },
    { "it is disposed as before", it_is_disposed_as_before })

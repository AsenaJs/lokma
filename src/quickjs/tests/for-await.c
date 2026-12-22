#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// Runs `body` as an async function and compares what it wrote into `log`.
static bool logs(const char *body, const char *expected)
{
    JSValue text = JS_NewString(ctx, body);
    give("body", lk_own(ctx, text));
    give("expected", lk_own(ctx, JS_NewString(ctx, expected)));
    js("log.length = 0; new (Object.getPrototypeOf(async () => {}).constructor)(body)().catch(error => log.push('escaped ' + error.message));");
    jobs();
    if (holds("log.join() === expected && unhandled.length === 0"))
        return true;
    const char *seen = JS_ToCString(ctx, lk_decode(js("log.join() + ' / ' + unhandled.join()")));
    printf("     %s\n", seen);
    JS_FreeCString(ctx, seen);
    return false;
}

static void track(JSContext *asked, JSValueConst promise, JSValueConst reason, bool is_handled, void *opaque)
{
    give("reason", lk_peek(reason));
    js(is_handled ? "unhandled.pop()" : "unhandled.push(String(reason))");
}

static void starts(void)
{
    JS_SetHostPromiseRejectionTracker(rt, track, NULL);
    js("var log = [], unhandled = [];"
       "var values = (next, close) => ({ [Symbol.asyncIterator]: () => ({ next, return: close }) });"
       "var one = async () => ({ value: 1, done: false });"
       "var slow = async () => { log.push('return'); await 1; await 2; log.push('returned'); return {} };");
}

static void waits_when_the_body_throws(void)
{
    CHECK(logs("try { for await (const x of values(one, slow)) throw new Error('body') } catch (error) { log.push(error.message) }",
        "return,returned,body"));
    CHECK(logs("async function* few() { try { yield 1 } finally { await 1; log.push('finally') } }"
               "try { for await (const x of few()) throw new Error('body') } catch (error) { log.push(error.message) }",
        "finally,body"));
    CHECK(logs("try { for await (const { a: { b } } of values(async () => ({ value: {}, done: false }), slow)); } catch (error) { log.push(error.name) }",
        "return,returned,TypeError"));
    CHECK(logs("outer: for await (const x of values(one, slow)) { try { for await (const y of values(one, slow)) throw 1 } catch { log.push('caught'); break outer } } log.push('end')",
        "return,returned,caught,return,returned,end"));
    CHECK(logs("async function* passing() { for await (const x of values(one, slow)) yield x }"
               "const it = passing(); await it.next(); try { await it.throw(new Error('thrown in')) } catch (error) { log.push(error.message) }",
        "return,returned,thrown in"));
}

static void keeps_the_error_of_the_body(void)
{
    CHECK(logs("try { for await (const x of values(one, async () => { throw new Error('return') })) throw new Error('body') } catch (error) { log.push(error.message) }", "body"));
    CHECK(logs("try { for await (const x of values(one, () => { throw new Error('return') })) throw new Error('body') } catch (error) { log.push(error.message) }", "body"));
    CHECK(logs("try { for await (const x of values(one, 5)) throw new Error('body') } catch (error) { log.push(error.message) }", "body"));
    CHECK(logs("try { for await (const x of values(one, () => 5)) throw new Error('body') } catch (error) { log.push(error.message) }", "body"));
    CHECK(logs("try { for await (const x of values(one)) throw new Error('body') } catch (error) { log.push(error.message) }", "body"));
    CHECK(logs("try { for await (const x of values(one, null)) throw undefined } catch (error) { log.push(typeof error) }", "undefined"));
}

static void does_not_close_what_failed(void)
{
    CHECK(logs("try { for await (const x of values(() => { throw new Error('next') }, slow)); } catch (error) { log.push(error.message) }", "next"));
    CHECK(logs("try { for await (const x of values(async () => { throw new Error('next') }, slow)); } catch (error) { log.push(error.message) }", "next"));
    CHECK(logs("try { for await (const x of values(() => 5, slow)); } catch (error) { log.push(error.name) }", "TypeError"));
    CHECK(logs("try { for await (const x of values(() => ({ get done() { throw new Error('done') } }), slow)); } catch (error) { log.push(error.message) }", "done"));
    CHECK(logs("let count = 0; try { for await (const x of values(async () => { if (count++) throw new Error('second'); return { value: 1 } }, slow)) log.push(x) } catch (error) { log.push(error.message) }",
        "1,second"));
}

static void closes_what_it_wraps(void)
{
    js("var plain = (value, done) => ({ [Symbol.iterator]: () => ({ next: () => ({ value: value(), done }), return() { log.push('return'); return {} } }) });");
    CHECK(logs("try { for await (const x of plain(() => Promise.reject(new Error('value')), false)); } catch (error) { log.push(error.message) }", "return,value"));
    CHECK(logs("try { for await (const x of plain(() => Object.defineProperty(Promise.resolve(), 'constructor', { get() { throw new Error('constructor') } }), false)); } catch (error) { log.push(error.message) }",
        "return,constructor"));
    CHECK(logs("try { for await (const x of plain(() => Promise.reject(new Error('last')), true)); } catch (error) { log.push(error.message) }", "last"));
    CHECK(logs("try { for await (const x of plain(() => 1, false)) throw new Error('body') } catch (error) { log.push(error.message) }", "return,body"));
    CHECK(logs("async function* all() { yield* plain(() => Promise.reject(new Error('value')), false) }"
               "try { await all().next() } catch (error) { log.push(error.message) }",
        "return,value"));
}

static void ends_as_before(void)
{
    CHECK(logs("for await (const x of [Promise.resolve(1), 2]) log.push(x); log.push('end')", "1,2,end"));
    CHECK(logs("for await (const x of values(one, slow)) break; log.push('end')", "return,returned,end"));
    CHECK(logs("log.push(await (async () => { for await (const x of values(one, slow)) return 'value' })())", "return,returned,value"));
    CHECK(logs("let left = 3; for await (const x of values(one, slow)) { if (--left) continue; break } log.push(left)", "return,returned,0"));
    CHECK(logs("try { for await (const x of values(one, async () => { throw new Error('return') })) break } catch (error) { log.push(error.message) }", "return"));
    CHECK(logs("async function* passing() { for await (const x of values(one, slow)) yield x }"
               "const it = passing(); await it.next(); log.push((await it.return(7)).value)",
        "return,returned,7"));
}

RUN_TESTS(
    { "starts", starts },
    { "waits when the body throws", waits_when_the_body_throws },
    { "keeps the error of the body", keeps_the_error_of_the_body },
    { "does not close what failed", does_not_close_what_failed },
    { "closes what it wraps", closes_what_it_wraps },
    { "ends as before", ends_as_before })

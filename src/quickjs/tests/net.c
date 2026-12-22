#include "harness.h"

static LkValue entered = LK_UNDEFINED;
static int enters;
static int leaves;

LkValue Bun__AsyncContext__enter(JSContext *asked, LkValue snapshot)
{
    LkValue previous = entered;
    entered = snapshot;
    enters++;
    return previous;
}

void Bun__AsyncContext__leave(JSContext *asked, LkValue previous)
{
    entered = previous;
    leaves++;
}

#include "../glue/net.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static int unhandled;
static int handled_later;

static void tracker(JSContext *asked, JSValueConst promise, JSValueConst reason, bool is_handled, void *opaque)
{
    if (is_handled)
        handled_later++;
    else
        unhandled++;
}

static LkValue observe(const char *promise, const char *then)
{
    LkValue argv[4] = { js(promise), js(then), js("onFulfilled"), js("onRejected") };
    LkCallFrame frame = { .ctx = ctx, .callee = LK_UNDEFINED, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 4, .argv = argv };
    return jsObservePromise(ctx, &frame);
}

static bool promise_is_marked(const char *name)
{
    JSValue promise = lk_dup(js(name));
    bool handled = ((JSPromiseData *)JS_GetOpaque(promise, JS_CLASS_PROMISE))->is_handled;
    JS_FreeValue(ctx, promise);
    return handled;
}

static void reset_reactions(void)
{
    JS_SetHostPromiseRejectionTracker(rt, tracker, NULL);
    js("var seen = []; var onFulfilled = v => seen.push('fulfilled ' + v); var onRejected = e => seen.push('rejected ' + e);");
    unhandled = 0;
    handled_later = 0;
}

static void observes_a_pending_promise(void)
{
    reset_reactions();
    js("var settle; var pending = new Promise((resolve, reject) => settle = reject);");
    CHECK(observe("pending", "pending.then") == LK_TRUE);
    js("settle('late')");
    CHECK(unhandled == 1 && handled_later == 0);
    jobs();
    CHECK(holds("seen.join() === 'rejected late'"));
}

static void leaves_a_rejected_promise_unhandled(void)
{
    reset_reactions();
    js("var rejected = Promise.reject('early');");
    CHECK(unhandled == 1);
    CHECK(observe("rejected", "rejected.then") == LK_TRUE);
    CHECK(handled_later == 0 && !promise_is_marked("rejected"));
    jobs();
    CHECK(holds("seen.join() === 'rejected early'"));
    js("rejected.catch(() => {})");
    CHECK(handled_later == 1);
    jobs();
}

static void keeps_a_handled_promise_handled(void)
{
    reset_reactions();
    js("var caught = Promise.reject('caught'); caught.catch(() => {});");
    CHECK(unhandled == 1 && handled_later == 1);
    CHECK(observe("caught", "caught.then") == LK_TRUE);
    CHECK(promise_is_marked("caught"));
    jobs();
    CHECK(holds("seen.join() === 'rejected caught'"));
}

static void refuses_what_is_no_promise(void)
{
    reset_reactions();
    CHECK(observe("({ then() {} })", "undefined") == LK_FALSE);
    CHECK(observe("1", "undefined") == LK_FALSE);
    LkCallFrame frame = { .ctx = ctx, .callee = LK_UNDEFINED, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 0, .argv = NULL };
    CHECK(jsObservePromise(ctx, &frame) == LK_FALSE);
    jobs();
    CHECK(holds("seen.length === 0"));
}

static void refuses_a_subclass_with_a_then_of_its_own(void)
{
    reset_reactions();
    js("var Lazy = class extends Promise { then(a, b) { return super.then(a, b); } }; var lazy = Lazy.resolve(1);");
    CHECK(observe("lazy", "lazy.then") == LK_FALSE);
    js("var Plain = class extends Promise {}; var plain = Plain.resolve(2);");
    CHECK(observe("plain", "plain.then") == LK_TRUE);
    jobs();
    CHECK(holds("seen.join() === 'fulfilled 2'"));
}

static void fills_a_weak_map(void)
{
    js("var key = {}; var other = {};");
    LkValue map = Bun__addToWeakMap(ctx, LK_UNDEFINED, js("key"), js("'8-bit'"));
    give("map", map);
    CHECK(holds("map instanceof WeakMap && map.get(key) === '8-bit'"));
    CHECK(Bun__addToWeakMap(ctx, map, js("other"), js("'ünï ☃'")) == map);
    CHECK(holds("map.get(other) === 'ünï ☃' && map.has(key)"));
    CHECK(Bun__addToWeakMap(ctx, map, js("1"), js("2")) == LK_EMPTY);
    CHECK(threw("TypeError"));
    js("key = other = map = undefined;");
    collect();
}

static JSValue active_context(JSContext *asked, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return lk_dup(entered);
}

static void calls_in_the_given_context(void)
{
    enters = leaves = 0;
    give("active", lk_own(ctx, JS_NewCFunction(ctx, active_context, "active", 0)));
    js("var calls = [], during = []; var earlier = { earlier: 1 }; var stores = { store: 1 };"
       "var record = function (...args) { during.push(active()); calls.push([this === undefined, ...args]); return args.length; };");
    LkValue earlier = js("earlier");
    LkValue stores = js("stores");
    LkValue arguments[2] = { js("'a'"), js("2") };
    entered = earlier;
    CHECK(Bun__callInAsyncLocalStores(ctx, js("record"), stores, arguments, 2) == js("2"));
    CHECK(holds("during.length === 1 && during[0] === stores"));
    CHECK(enters == 1 && leaves == 1 && entered == earlier);
    CHECK(Bun__callInAsyncLocalStores(ctx, js("record"), LK_UNDEFINED, NULL, 0) == js("0"));
    CHECK(holds("during.length === 2 && during[1] === earlier"));
    CHECK(entered == earlier);
    CHECK(Bun__callInAsyncLocalStores(ctx, js("record"), LK_NULL, NULL, 0) == js("0"));
    CHECK(holds("during.length === 3 && during[2] === earlier"));
    CHECK(enters == 1 && leaves == 1 && entered == earlier);
    CHECK(holds("calls.length === 3 && calls[0][1] === 'a' && calls[0][2] === 2"));
    CHECK(Bun__callInAsyncLocalStores(ctx, js("(function () { during.push(active()); throw new RangeError('x'); })"), stores, NULL, 0) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(holds("during.length === 4 && during[3] === stores"));
    CHECK(enters == 2 && leaves == 2 && entered == earlier);
    CHECK(!Bun__VM__hasCompiledCode(ctx));
    entered = LK_UNDEFINED;
}

RUN_TESTS(
    { "observes a pending promise", observes_a_pending_promise },
    { "leaves a rejected promise unhandled", leaves_a_rejected_promise_unhandled },
    { "keeps a handled promise handled", keeps_a_handled_promise_handled },
    { "refuses what is no promise", refuses_what_is_no_promise },
    { "refuses a subclass with a then of its own", refuses_a_subclass_with_a_then_of_its_own },
    { "fills a weak map", fills_a_weak_map },
    { "calls in the given context", calls_in_the_given_context })

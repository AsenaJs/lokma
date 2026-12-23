#include "harness.h"
#include "../glue/streams.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char *loaded;

JSValue lk_error_inspected(JSContext *asked, LkValue value)
{
    give("asked", value);
    LkValue text = js("if (asked === 'refuse') throw new TypeError('no'); 'inspected ' + typeof asked");
    return text == LK_EMPTY ? JS_EXCEPTION : lk_dup(text);
}

int32_t lk_builtin_module_id(const char *name, size_t length)
{
    loaded = name;
    return strncmp(name, "internal:webstreams/", 20) ? -1 : 7;
}

LkValue lk_builtin_module(JSContext *asked, uint32_t id)
{
    CHECK(id == 7);
    return js("exports()");
}

static int removed;

void *Bun__Bindgen__AbortSignal__fromJS(LkValue value)
{
    give("asked", value);
    return holds("asked.isSignal === true") ? &removed : NULL;
}

bool Bun__Bindgen__AbortSignalMemberFunction__isAborted(JSContext *asked, LkValue signal)
{
    give("asked", signal);
    return holds("asked.aborted");
}

LkValue Bun__Bindgen__AbortSignalMemberFunction__abortReason(JSContext *asked, LkValue signal)
{
    return lk_own(asked, JS_GetPropertyStr(asked, lk_decode(signal), "reason"));
}

LkValue Bun__Bindgen__AbortSignalMemberFunction__addAbortAlgorithm(JSContext *asked, LkValue signal, LkValue algorithm)
{
    give("algorithm", algorithm);
    return js("41 + 1");
}

LkValue Bun__Bindgen__AbortSignalMemberFunction__removeAbortAlgorithm(JSContext *asked, LkValue signal, double id)
{
    removed = (int)id;
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__AbortControllerMemberFunction__createForStream(JSContext *asked)
{
    return js("({ signal: { isSignal: true, aborted: false } })");
}

LkValue Bun__Bindgen__AbortControllerMemberFunction__abortForStream(JSContext *asked, LkValue controller, LkValue reason)
{
    give("asked", controller);
    give("reason", reason);
    return js("if (reason === 'refuse') throw new TypeError('no'); asked.signal.aborted = true; asked.signal.reason = reason; undefined");
}

LkValue Bun__Bindgen__AbortControllerMemberFunction__signal(JSContext *asked, LkValue controller)
{
    return lk_own(asked, JS_GetPropertyStr(asked, lk_decode(controller), "signal"));
}

/// Runs the jobs until one ends with an error, which it leaves pending.
static bool jobs_end_well(void)
{
    JSContext *job;
    int result;
    while ((result = JS_ExecutePendingJob(rt, &job)) > 0)
        ;
    return result == 0;
}

static int attached;

void Bun__attachAsyncStackFromPromise(JSContext *asked, LkValue error, LkValue promise)
{
    attached++;
}

static void binds(void)
{
    LkValue binding = createWebStreamsBinding(ctx);
    CHECK(binding != LK_EMPTY);
    give("binding", binding);
    CHECK(holds("Object.getPrototypeOf(binding) === null"));
    CHECK(holds("Object.keys(binding).join() === 'react,defer,isPlainPromise,isStackLow,constructorOf,bind,createAbortController,abort,"
                "signalOf,isAbortSignal,isAborted,abortReason,addAbortAlgorithm,removeAbortAlgorithm,inspectValue,attachAsyncStack'"));
    js("var seen = []; var note = name => value => void seen.push(name + value);");
}

static void attaches_stacks(void)
{
    js("binding.attachAsyncStack('text', Promise.resolve()); binding.attachAsyncStack(new Error(), {});");
    CHECK(attached == 0);
    js("binding.attachAsyncStack(new Error(), Promise.resolve());");
    CHECK(attached == 1);
}

static void constructs(void)
{
    js("var made = binding.constructorOf(function Thing(a, b) { 'use strict'; return { target: this, a, b, count: arguments.length }; });");
    CHECK(holds("made.name === 'Thing' && made.length === 2 && String(made).includes('[native code]')"));
    CHECK(holds("Reflect.ownKeys(made).join() === 'length,name'"));
    CHECK(holds("new made(1).target === made && new made(1).count === 1"));
    CHECK(holds("made.call({}, 1).target === undefined"));
    CHECK(holds("Reflect.construct(made, [], Object).target === Object"));
    js("var failing = binding.constructorOf(function Failing() { throw new RangeError('no'); });"
       "var caught; try { new failing(); } catch (error) { caught = error; }");
    CHECK(holds("caught instanceof RangeError"));
    js("var caught; var unreadable = key => new Proxy(function () {}, { get(target, asked) { if (asked === key) throw new RangeError(key); return target[asked]; } });"
       "for (const key of ['name', 'length']) { caught = undefined; try { binding.constructorOf(unreadable(key)); } catch (error) { caught = error; }"
       " if (!(caught instanceof RangeError)) throw caught; }");
    CHECK(holds("caught.message === 'length'"));
}

static void binds_functions(void)
{
    js("var saved = Function.prototype.bind; Function.prototype.bind = () => { throw new Error('of the program'); };"
       "var bound = binding.bind.call(function add(a, b) { return this.base + a + b; }, { base: 1 }, 2);"
       "Function.prototype.bind = saved;");
    CHECK(holds("bound(3) === 6 && bound.name === 'bound add' && bound.length === 1"));
}

static void reacts(void)
{
    js("var settle; var promise = new Promise((...both) => settle = both);"
       "binding.react(promise, note('fulfilled '), note('rejected '));"
       "binding.react(Promise.reject('no'), note('fulfilled '), note('rejected '));"
       "seen.push('sync'); settle[0]('yes');");
    CHECK(jobs_end_well());
    CHECK(holds("seen.splice(0).join() === 'sync,rejected no,fulfilled yes'"));

    js("var reads = 0; var watched = Promise.resolve(1);"
       "Object.defineProperty(watched, 'then', { get() { reads++ } });"
       "Object.defineProperty(watched, 'constructor', { get() { reads++ } });"
       "binding.react(watched, note(''), note(''));");
    CHECK(jobs_end_well());
    CHECK(holds("reads === 0 && seen.splice(0).join() === '1'"));

    js("binding.react(Promise.resolve(1), () => { throw new RangeError('from a handler') }, note(''))");
    CHECK(!jobs_end_well());
    CHECK(threw("RangeError"));

    js("binding.react({ then() {} }, note(''), note(''))");
    CHECK(threw("TypeError"));
}

static void defers(void)
{
    js("binding.defer((first, second) => seen.push(first, second), 1, 2);"
       "binding.defer((...all) => seen.push(all.length, all[1]), 3); seen.push('sync')");
    CHECK(jobs_end_well());
    CHECK(holds("seen.splice(0).join() === 'sync,1,2,2,'"));
    js("binding.defer(() => { throw new RangeError('from a job') })");
    CHECK(!jobs_end_well());
    CHECK(threw("RangeError"));
}

static void knows_plain_promises(void)
{
    CHECK(holds("binding.isPlainPromise(Promise.resolve(1))"));
    CHECK(holds("binding.isPlainPromise((async () => {})())"));
    CHECK(holds("!binding.isPlainPromise(1) && !binding.isPlainPromise({}) && !binding.isPlainPromise()"));
    CHECK(holds("!binding.isPlainPromise(new (class extends Promise {})(() => {}))"));
    CHECK(holds("!binding.isPlainPromise(Object.assign(Promise.resolve(1), { then() {} }))"));
    CHECK(holds("!binding.isPlainPromise(new Proxy(Promise.resolve(1), {}))"));
    CHECK(holds("var then = Promise.prototype.then; Promise.prototype.then = function () {};"
                "var plain = binding.isPlainPromise(Promise.resolve(1)); Promise.prototype.then = then; !plain"));
    CHECK(holds("Object.defineProperty(Promise.prototype, 'then', { get: () => then, configurable: true });"
                "plain = binding.isPlainPromise(Promise.resolve(1));"
                "Object.defineProperty(Promise.prototype, 'then', { value: then, configurable: true, writable: true }); !plain"));
    CHECK(holds("binding.isPlainPromise(Promise.resolve(1))"));
}

static void measures_the_stack(void)
{
    CHECK(holds("!binding.isStackLow()"));
    CHECK(holds("var until = (ends, depth = 0) => { try { return ends() ? depth : until(ends, depth + 1) } catch { return depth } };"
                "var low = until(binding.isStackLow), all = until(() => false); low > 0 && low < all * 0.9"));
}

static void aborts(void)
{
    CHECK(holds("var controller = binding.createAbortController(); var signal = binding.signalOf(controller); signal.isSignal"));
    CHECK(holds("binding.isAbortSignal(signal) && !binding.isAbortSignal({}) && !binding.isAbortSignal(1) && !binding.isAbortSignal()"));
    CHECK(holds("!binding.isAborted(signal)"));
    CHECK(holds("var job = () => {}; binding.addAbortAlgorithm(signal, job) === 42 && algorithm === job"));
    js("binding.removeAbortAlgorithm(signal, 42)");
    CHECK(removed == 42);
    js("binding.removeAbortAlgorithm(signal, Symbol())");
    CHECK(threw("TypeError"));
    CHECK(holds("binding.abort(controller, 'why'); binding.isAborted(signal) && binding.abortReason(signal) === 'why'"));
    js("binding.abort(controller, 'refuse')");
    CHECK(threw("TypeError"));
}

static void inspects(void)
{
    CHECK(holds("binding.inspectValue(1) === 'inspected number' && binding.inspectValue() === 'inspected undefined'"));
    js("binding.inspectValue('refuse')");
    CHECK(threw("TypeError"));
}

static void gives_exports(void)
{
    js("var exports = () => ({ ReadableStream: 'R', ReadableStreamBYOBReader: 'B', WritableStream: 'W', TransformStream: 'T',"
       "CountQueuingStrategy: 'C', closedPromise: (...all) => 'closed' + all, controllerError: (...all) => 'error' + all })");
    const struct {
        LkValue (*get)(JSContext *asked);
        const char *module;
        const char *check;
    } classes[] = {
        { getReadableStreamConstructor, "internal:webstreams/readable", "given === 'R'" },
        { getReadableStreamBYOBReaderConstructor, "internal:webstreams/bytes", "given === 'B'" },
        { getWritableStreamConstructor, "internal:webstreams/writable", "given === 'W'" },
        { getTransformStreamConstructor, "internal:webstreams/transform", "given === 'T'" },
        { getCountQueuingStrategyConstructor, "internal:webstreams/strategies", "given === 'C'" },
    };
    for (size_t i = 0; i < countof(classes); i++) {
        give("given", classes[i].get(ctx));
        CHECK(!strcmp(loaded, classes[i].module));
        CHECK(holds(classes[i].check));
    }
    LkValue arguments[] = { js("'s'"), js("'e'") };
    LkCallFrame frame = { .ctx = ctx, .callee = LK_UNDEFINED, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 2, .argv = arguments };
    give("given", jsWebStreamControllerError(ctx, &frame));
    CHECK(holds("given === 'errors,e'"));
    frame.argc = 1;
    give("given", jsWebStreamClosedPromise(ctx, &frame));
    CHECK(holds("given === 'closeds'"));
    CHECK(!strcmp(loaded, "internal:webstreams/node"));

    js("exports = () => { throw new SyntaxError('broken module') }");
    CHECK(getReadableStreamConstructor(ctx) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    CHECK(jsWebStreamClosedPromise(ctx, &frame) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
}

RUN_TESTS(
    { "binds", binds },
    { "reacts", reacts },
    { "defers", defers },
    { "knows plain promises", knows_plain_promises },
    { "measures the stack", measures_the_stack },
    { "aborts", aborts },
    { "inspects", inspects },
    { "gives exports", gives_exports },
    { "makes constructors", constructs },
    { "attaches async stacks", attaches_stacks },
    { "binds functions", binds_functions })

#include "harness.h"

#include <errno.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

/// Runs every built-in function whose work a script can make as long as it likes, each in a process of its own, against a deadline that the host
/// gives in the handler for interrupts. The host says it once, the script has to stop soon after it, and none of its functions may run behind it.
/// A few others are stopped at one question after the other. `LOKMA_DEADLINE_ONLY=<name>` runs one, and
/// `LOKMA_DEADLINE_ONLY=questions` those few, `LOKMA_DEADLINE_TIMES=1` prints how
/// long each took to stop.

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char programs[] = {
#embed "deadline/programs.js"
    , 0
};

enum {
    /// When the host wants a stop, in milliseconds of the processor.
    DEADLINE = 60,
    /// How much later the script may stop at most, and when it counts as one that never stops. The sanitizers make everything up to twenty times
    /// slower, and a collection at every allocation makes it slower still.
#ifdef FORCE_GC_AT_MALLOC
    LATE = 9000,
    NEVER = 20000,
#else
    LATE = 700,
    NEVER = 6000,
#endif
    /// All functions of the host together get a second behind a stop.
    LATE_OF_HOST = LATE + 1300,
    WORKERS = 3,
};

typedef struct Outcome {
    char name[60];
    char error[120];
    int late;
    bool has_ended, was_stopped;
} Outcome;

static Outcome *outcomes;
static double wanted;

static double processor_time(void)
{
    struct timespec now;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &now);
    return now.tv_sec * 1e3 + now.tv_nsec / 1e6;
}

/// Whether the host wants its stop until it has it, as a `timeout` of `node:vm` does, and not only once.
static bool wants_on;

static int is_late(JSContext *c, void *opaque)
{
    if (processor_time() <= wanted)
        return false;
    if (!wants_on)
        wanted = 1e18;
    return true;
}

static double begun;

/// For a program that prepares something: only what comes behind this call is stopped.
static JSValue begin(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    begun = processor_time();
    wanted = begun + DEADLINE;
    return JS_UNDEFINED;
}

/// A function of the host that calls each of its arguments. It takes the stop that ends one, and goes on with the next.
static JSValue tell(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    for (int i = 0; i < argc; i++) {
        JSValue result = JS_Call(c, argv[i], JS_UNDEFINED, 0, NULL);
        if (JS_IsException(result)) {
            JSValue error = JS_GetException(c);
            if (JS_IsUncatchableError(error))
                js_host_takes_stop(JS_GetRuntime(c));
            JS_FreeValue(c, error);
        }
        JS_FreeValue(c, result);
    }
    return JS_UNDEFINED;
}

static JSValue as_own(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    JS_GetFunctionBytecode(argv[0])->is_builtin = true;
    return JS_DupValue(c, argv[0]);
}

static void give_host(JSContext *c)
{
    JSValue global = JS_GetGlobalObject(c);
    JS_SetPropertyStr(c, global, "tell", JS_NewCFunction(c, tell, "tell", 0));
    JS_SetPropertyStr(c, global, "asOwn", JS_NewCFunction(c, as_own, "asOwn", 1));
    JS_FreeValue(c, global);
}

/// `structuredClone()` of a host that has only the engine.
static JSValue copy_by_bytes(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    size_t size;
    uint8_t *bytes = JS_WriteObject(c, &size, argv[0], JS_WRITE_OBJ_REFERENCE);
    if (!bytes)
        return JS_EXCEPTION;
    JSValue copy = JS_ReadObject(c, bytes, size, JS_READ_OBJ_REFERENCE);
    js_free(c, bytes);
    return copy;
}

static void run_one(int index)
{
    Outcome *outcome = &outcomes[index];
    JSRuntime *r = JS_NewRuntime();
    JSContext *c = JS_NewContext(r);
    JS_SetMaxStackSize(r, 1024 * 1024);
    JS_SetMemoryLimit(r, (size_t)200 << 20);
    JS_SetInterruptHandler(r, is_late, NULL);
    wanted = 1e18;
    JSValue global = JS_GetGlobalObject(c);
    JS_SetPropertyStr(c, global, "begin", JS_NewCFunction(c, begin, "begin", 0));
    JS_SetPropertyStr(c, global, "clone", JS_NewCFunction(c, copy_by_bytes, "clone", 1));
    JS_FreeValue(c, global);
    wants_on = !strncmp(outcome->name, "host: ", 6);
    give_host(c);
    JSValue all = JS_Eval(c, programs, strlen(programs), "programs.js", JS_EVAL_TYPE_GLOBAL);
    JSValue function = JS_GetPropertyStr(c, all, outcome->name);
    const char *source = JS_ToCString(c, function);
    begun = processor_time();
    if (source && !strstr(source, "begin()"))
        wanted = begun + DEADLINE;
    JS_FreeCString(c, source);
    JSValue result = JS_Call(c, function, JS_UNDEFINED, 0, NULL);
    outcome->late = processor_time() - begun - DEADLINE;
    wanted = 1e18;
    if (JS_IsException(result)) {
        JSValue error = JS_GetException(c);
        const char *text = JS_ToCString(c, error);
        snprintf(outcome->error, sizeof(outcome->error), "%s", text ? text : "?");
        outcome->was_stopped = JS_IsUncatchableError(error);
        JS_FreeCString(c, text);
        JS_FreeValue(c, error);
    }
    JS_FreeValue(c, result);
    static const char last[] = "globalThis.ran ? 'a function ran behind the stop' : [3, 1, 2].sort().concat([4]).join()";
    JSValue after = JS_Eval(c, last, strlen(last), "after.js", JS_EVAL_TYPE_GLOBAL);
    const char *text = JS_ToCString(c, after);
    if (!text || strcmp(text, "1,2,3,4"))
        snprintf(outcome->error, sizeof(outcome->error), "afterwards: %s", text ? text : "?");
    else
        outcome->has_ended = true;
    JS_FreeCString(c, text);
    JS_FreeValue(c, after);
    JS_FreeValue(c, function);
    JS_FreeValue(c, all);
    JS_FreeContext(c);
    JS_FreeRuntime(r);
}

static int read_names(void)
{
    int fits = 0;
    JSRuntime *r = JS_NewRuntime();
    JSContext *c = JS_NewContext(r);
    JSValue global = JS_GetGlobalObject(c);
    JS_SetPropertyStr(c, global, "clone", JS_NewCFunction(c, copy_by_bytes, "clone", 1));
    JS_FreeValue(c, global);
    JSValue all = JS_Eval(c, programs, strlen(programs), "programs.js", JS_EVAL_TYPE_GLOBAL);
    JSPropertyEnum *names = NULL;
    uint32_t count = 0;
    if (JS_IsException(all) || JS_GetOwnPropertyNames(c, &names, &count, all, JS_GPN_STRING_MASK)) {
        JSValue error = JS_GetException(c);
        printf("FAIL the programs cannot be read: %s\n", JS_ToCString(c, error));
        exit(1);
    }
    const char *only = getenv("LOKMA_DEADLINE_ONLY");
    for (uint32_t i = 0; i < count; i++) {
        const char *name = JS_AtomToCString(c, names[i].atom);
        if (!only || !strcmp(only, name))
            snprintf(outcomes[fits++].name, sizeof(outcomes[0].name), "%s", name);
        JS_FreeCString(c, name);
    }
    JS_FreePropertyEnum(c, names, count);
    JS_FreeValue(c, all);
    JS_FreeContext(c);
    JS_FreeRuntime(r);
    if (!fits) {
        printf("FAIL there is no program %s\n", only ? only : "at all");
        exit(1);
    }
    return fits;
}

static int questions, stop_at_question;

static int is_the_question(JSContext *c, void *opaque)
{
    return ++questions == stop_at_question;
}

/// Stops each of these at its first question, then at its second one, from the eighth on at every eighth, until it ends before. The stop has to come out as a stop, although the
/// script catches what it can. The functions that a script leaves for the stack of an error must not run for it: they take away the memory over
/// which the function that is being stopped still goes.
static void stop_at_the_questions(void)
{
    static const char prepare[] = "globalThis.ran = 0; globalThis.fill = [];"
                                  "globalThis.t = new Float64Array(1 << 14).map((_, i) => i * 7919 % 16411); globalThis.a = Array.from(t);"
                                  "globalThis.expression = '/' + 'b'.repeat(1 << 18) + \"'\\u0101\" + 'b'.repeat(5000) + '/';"
                                  "globalThis.marks = 'a' + '\\u0301\\u0316'.repeat(1 << 13);"
                                  "Error.prepareStackTrace = () => { ran++; if (!t.buffer.detached) t.buffer.transfer(16); a.length = 0;"
                                  "    for (let i = 0; i < 40; i++) fill.push(new Float64Array(2000).fill(i)); return 'x'; };"
                                  "Object.defineProperty(Error, 'stackTraceLimit', { get() { ran++; return 5; } });";
    static const struct { const char *name, *source; int least; } asked[] = {
        { "sort of a typed array", "t.sort()", 20 },
        { "toSorted of a typed array", "t.toSorted()", 20 },
        { "sort of an array", "a.sort((x, y) => x - y)", 20 },
        { "sort of an array as texts", "a.sort()", 20 },
        { "join of a typed array", "t.join()", 1 },
        { "set of a typed array", "new Int32Array(1 << 14).set(t)", 1 },
        { "normalize", "marks.normalize('NFC')", 5 },
        { "a class", "new RegExp('[' + '\\\\p{L}'.repeat(200) + ']', 'iv')", 20 },
        { "unregister of a token that nobody has", "{ const token = {}, a = Array.from({ length: 1 << 12 }, () => new WeakRef(token)), r = new FinalizationRegistry(isNaN); for (let i = 0; i < 400; i++) r.unregister(token) }", 15 },
        { "a long text behind (?<=", "new RegExp('(?<=' + 'a'.repeat(1 << 13) + ')b')", 20 },
        { "resize under many views", "const b = new ArrayBuffer(8, { maxByteLength: 16 }), views = Array.from({ length: 2000 }, () => new Uint8Array(b)); for (let i = 0; i < 200; i++) { b.resize(16); b.resize(8) }", 15 },
        { "a list of the letters of a text", "[...'a'.repeat(1 << 20)]", 50 },
        { "a call of an object with a long name", "({ [Symbol.toStringTag]: '\\u0101'.repeat(1 << 18) })()", 1 },
        { "a class with a long name called", "({ ['\\u0101'.repeat(1 << 18)]: class {} })['\\u0101'.repeat(1 << 18)]()", 1 },
        { "a call of a BigInt", "(0, 1n << 200000n)()", 20 },
        { "an expression behind a parenthesis", "(0, eval)('(' + expression + ')')", 2 },
        { "an expression in the head of an arrow", "(0, eval)('((x = ' + expression + ') => x)')", 2 },
    };
    for (int i = 0; i < countof(asked); i++) {
        char source[400];
        snprintf(source, sizeof(source), "try { %s; 'ended' } catch (error) { 'caught ' + error }", asked[i].source);
        bool has_ended = false;
        for (stop_at_question = 1; !has_ended && stop_at_question < 400; stop_at_question += stop_at_question < 8 ? 1 : 8) {
            JSRuntime *r = JS_NewRuntime();
            JSContext *c = JS_NewContext(r);
            JS_FreeValue(c, JS_Eval(c, prepare, strlen(prepare), "prepare.js", JS_EVAL_TYPE_GLOBAL));
            questions = 0;
            JS_SetInterruptHandler(r, is_the_question, NULL);
            JSValue result = JS_Eval(c, source, strlen(source), "asked.js", JS_EVAL_TYPE_GLOBAL);
            JS_SetInterruptHandler(r, NULL, NULL);
            has_ended = questions < stop_at_question;
            JSValue error = JS_GetException(c);
            static const char last[] = "ran || fill.length ? 'a function ran' : [3, 1, 2].sort().join()";
            JSValue after = JS_Eval(c, last, strlen(last), "after.js", JS_EVAL_TYPE_GLOBAL);
            const char *text = JS_ToCString(c, has_ended || JS_IsException(result) ? after : result);
            checks++;
            if (has_ended ? JS_IsException(result) : !JS_IsUncatchableError(error) || !text || strcmp(text, "1,2,3")) {
                failures++;
                printf("FAIL %s, stopped at question %d: %s\n", asked[i].name, stop_at_question, text ? text : "?");
            }
            JS_FreeCString(c, text);
            JS_FreeValue(c, after);
            JS_FreeValue(c, error);
            JS_FreeValue(c, result);
            JS_FreeContext(c);
            JS_FreeRuntime(r);
        }
        checks++;
        if (!has_ended || questions < asked[i].least) {
            failures++;
            printf("FAIL %s asks %d times\n", asked[i].name, questions);
        } else if (getenv("LOKMA_DEADLINE_TIMES")) {
            printf("     asks %3d times  %s\n", questions, asked[i].name);
        }
    }
}

/// Asks again at the next chance, so that a stop can fall on every token.
static int is_the_dense_question(JSContext *c, void *opaque)
{
    c->interrupt_counter = 1;
    return ++questions == stop_at_question;
}

static char said[200];
static int said_before_the_stop;

/// What a script says, for a test that wants to know what it has done behind a stop.
static JSValue say(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    const char *text = JS_ToCString(c, argv[0]);
    size_t length = strlen(said);
    snprintf(said + length, sizeof(said) - length, "%s ", text ? text : "?");
    JS_FreeCString(c, text);
    return JS_UNDEFINED;
}

static int is_the_heard_question(JSContext *c, void *opaque)
{
    bool is_wanted = is_the_dense_question(c, opaque);
    if (is_wanted)
        said_before_the_stop = strlen(said);
    return is_wanted;
}

static JSContext *new_dense_context(int question)
{
    JSContext *c = JS_NewContext(JS_NewRuntime());
    c->interrupt_counter = 1;
    questions = 0;
    stop_at_question = question;
    JS_SetInterruptHandler(JS_GetRuntime(c), is_the_dense_question, NULL);
    return c;
}

static bool has_run(JSContext *c)
{
    JSValue global = JS_GetGlobalObject(c), ran = JS_GetPropertyStr(c, global, "ran");
    bool has = !JS_IsUndefined(ran);
    JS_FreeValue(c, ran);
    JS_FreeValue(c, global);
    return has;
}

static void free_dense_context(JSContext *c)
{
    JSRuntime *r = JS_GetRuntime(c);
    JS_FreeContext(c);
    JS_FreeRuntime(r);
}

/// An error is on its way into a function when `throw()` of a generator calls it, or an `await` whose promise was rejected. A stop at that moment has
/// to come out: the function has not run, and its error as the answer would be a wrong result. Nothing of the script runs behind the stop.
static void stop_before_a_thrown_error(void)
{
    static const struct { const char *name, *source; } thrown[] = {
        { "throw() of a generator", "function* g() { try { yield } finally { log('cleaned') } } const h = g(); h.next(); try { h.throw('thrown') } catch (e) { log(e) }" },
        { "throw() through yield*", "function* g() { try { yield } catch (e) { log('cleaned'); throw e } } function* f() { yield* g() } const h = f(); h.next(); try { h.throw('thrown') } catch (e) { log(e) }" },
        { "await of a rejected promise", "(async () => { try { await (async () => { try { await Promise.reject('thrown') } finally { log('cleaned') } })() } catch (e) { log(e) } })()" },
        { "throw() of an async generator", "async function* g() { try { yield } finally { log('cleaned') } } (async () => { const h = g(); await h.next(); try { await h.throw('thrown') } catch (e) { log(e) } })()" },
        { "for await over a rejected promise", "(async () => { try { for await (const x of [Promise.reject('thrown')]) log('no'); } catch (e) { log('cleaned'); log(e) } })()" },
    };
    for (int i = 0; i < countof(thrown); i++) {
        char source[500];
        snprintf(source, sizeof(source), "%s", thrown[i].source);
        for (int question = 1;; question++) {
            JSContext *c = new_dense_context(question), *ran;
            JSRuntime *r = JS_GetRuntime(c);
            JSValue global = JS_GetGlobalObject(c);
            JS_SetPropertyStr(c, global, "log", JS_NewCFunction(c, say, "log", 1));
            JS_FreeValue(c, global);
            JS_SetInterruptHandler(r, is_the_heard_question, NULL);
            said[0] = 0;
            said_before_the_stop = 0;
            JSValue result = JS_Eval(c, source, strlen(source), "thrown.js", JS_EVAL_TYPE_GLOBAL);
            while (!JS_HasException(c) && JS_ExecutePendingJob(r, &ran) > 0) {
            }
            JS_SetInterruptHandler(r, NULL, NULL);
            bool was_asked = questions >= question;
            JSValue error = JS_GetException(c);
            bool goes_on = said_before_the_stop != strlen(said);
            checks++;
            if (was_asked ? !JS_IsUncatchableError(error) || goes_on : strcmp(said, "cleaned thrown ") != 0) {
                failures++;
                printf("FAIL %s, stopped at question %d: %s%s%s\n", thrown[i].name, question, !was_asked || JS_IsUncatchableError(error) ? "" : "no stop came out, ", was_asked && goes_on ? "goes on behind the stop, " : "", said);
            }
            JS_FreeValue(c, error);
            JS_FreeValue(c, result);
            free_dense_context(c);
            if (!was_asked) {
                CHECK(question > 5);
                break;
            }
        }
    }
}

static int is_always_wanted(JSContext *c, void *opaque)
{
    questions++;
    return true;
}

/// Nobody is asked while a context is made: a stop would leave it half made. The host wants one all the time here, and much work is done already.
static void a_context_is_made_whole(void)
{
    static const char source[] = "Object.isFrozen(Object.getOwnPropertyDescriptor(Function.prototype, 'caller').get) && [3, 1].sort().join() === '1,3'";
    JSRuntime *r = JS_NewRuntime();
    JSContext *c = JS_NewContext(r);
    JS_SetInterruptHandler(r, is_always_wanted, NULL);
    questions = 0;
    for (int i = 0; i < 20; i++) {
        r->steps_done = i * 500;
        JSContext *second = JS_NewContext(r);
        CHECK(second && !questions && !JS_HasException(c));
        JS_SetInterruptHandler(r, NULL, NULL);
        JSValue result = JS_Eval(second, source, strlen(source), "whole.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_ToBool(second, result) == true);
        JS_FreeValue(second, result);
        JS_FreeContext(second);
        JS_SetInterruptHandler(r, is_always_wanted, NULL);
    }
    JS_FreeContext(c);
    JS_FreeRuntime(r);
}

/// Whoever refers weakly to an object leaves its list without a search, however many there are. One statement lets go of 100,000 of them here, and a
/// host could not stop it: in square time each of these takes seconds.
static void weak_references_leave_without_a_search(void)
{
#ifndef FORCE_GC_AT_MALLOC
    static const struct { const char *name, *before, *after; } weak[] = {
        { "WeakRef", "var a = Array.from({ length: 100000 }, () => new WeakRef(o))", "a.length = 0; o" },
        { "WeakMap", "var a = Array.from({ length: 100000 }, () => new WeakMap([[o, 1]]))", "a.length = 0; o" },
        { "WeakSet", "var a = Array.from({ length: 100000 }, () => new WeakSet([o]))", "a.length = 0; o" },
        { "delete of a WeakMap", "var a = Array.from({ length: 100000 }, () => new WeakMap([[o, 1]]))", "a.every((map) => map.delete(o)) && a.every((map) => !map.has(o))" },
        { "unregister", "var a = new FinalizationRegistry(isNaN); for (let i = 0; i < 100000; i++) a.register(o, i, i % 2 ? t : u)", "a.unregister(t) && !a.unregister(t) && a.unregister(u)" },
        { "FinalizationRegistry", "var a = new FinalizationRegistry(isNaN); for (let i = 0; i < 100000; i++) a.register(o, i)", "a = 0; o" },
        { "the object itself", "var a = Array.from({ length: 100000 }, (_, i) => i % 2 ? new WeakRef(o) : new WeakMap([[o, 1]]))", "o = 0; a[1].deref() === undefined" },
        { "an object that is everything", "var f = new FinalizationRegistry(isNaN), g = new FinalizationRegistry(isNaN), a = Array.from({ length: 100000 }, (_, i) => (i % 3 || f.register(o, i, o), i % 5 || g.register(o, i, i % 2 ? o : t), i % 2 ? new WeakRef(o) : new WeakMap([[o, 1]])))", "g.unregister(t); g.register(t, 1, o); o = 0; a[1].deref() === undefined && g.unregister(t) === false" },
    };
    for (int i = 0; i < countof(weak); i++) {
        JSRuntime *r = JS_NewRuntime();
        JSContext *c = JS_NewContext(r);
        JS_FreeValue(c, JS_Eval(c, "var o = {}, t = {}, u = {}", 26, "weak.js", JS_EVAL_TYPE_GLOBAL));
        JS_FreeValue(c, JS_Eval(c, weak[i].before, strlen(weak[i].before), "weak.js", JS_EVAL_TYPE_GLOBAL));
        double from = processor_time();
        JSValue result = JS_Eval(c, weak[i].after, strlen(weak[i].after), "weak.js", JS_EVAL_TYPE_GLOBAL);
        double taken = processor_time() - from;
        checks++;
        if (!JS_ToBool(c, result) || JS_HasException(c) || taken > 1000) {
            failures++;
            printf("FAIL %s: %.0f ms\n", weak[i].name, taken);
        }
        JS_FreeValue(c, result);
        JS_FreeContext(c);
        JS_FreeRuntime(r);
    }
#endif
}

static bool is_stop_wanted;

static JSValue want_stop(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    is_stop_wanted = true;
    c->interrupt_counter = JS_INTERRUPT_NOW;
    return JS_UNDEFINED;
}

/// The counter comes to its end by itself. In a watched run that puts the question off, so only a script that goes on for long is stopped.
static JSValue want_late_stop(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    is_stop_wanted = true;
    c->interrupt_counter = 1;
    return JS_UNDEFINED;
}

static int is_wanted_once(JSContext *c, void *opaque)
{
    bool is_wanted = is_stop_wanted;
    is_stop_wanted = false;
    return is_wanted;
}

static bool is_stopping_on;

static int is_wanted_from_then_on(JSContext *c, void *opaque)
{
    is_stopping_on |= is_stop_wanted;
    is_stop_wanted = false;
    return is_stopping_on;
}

/// Calls a function and drops its error whatever it is, as code of a host may do that does not know of stops.
static JSValue drop_error(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    JSValue result = JS_Call(c, argv[0], JS_UNDEFINED, 0, NULL);
    if (JS_IsException(result))
        JS_FreeValue(c, JS_GetException(c));
    JS_FreeValue(c, result);
    return JS_UNDEFINED;
}

/// The host goes on saying that it wants a stop, and somebody drops the first one. The next call or jump is stopped, in every context, and not the
/// one after another 10000. When the host has taken the stop, everything counts anew.
static void a_stop_comes_again(void)
{
    static const char source[] = "globalThis.steps = 0; dropError(() => { stop(); for (let i = 0; i < 9; i++); }); for (let i = 0; i < 9; i++) steps++;";
    JSRuntime *r = JS_NewRuntime();
    JSContext *contexts[] = { JS_NewContext(r), JS_NewContext(r) };
    JS_SetInterruptHandler(r, is_wanted_from_then_on, NULL);
    for (int i = 0; i < 4; i++) {
        JSContext *c = contexts[i % 2];
        JSValue global = JS_GetGlobalObject(c);
        JS_SetPropertyStr(c, global, "stop", JS_NewCFunction(c, want_stop, "stop", 0));
        JS_SetPropertyStr(c, global, "dropError", JS_NewCFunction(contexts[i / 2], drop_error, "dropError", 1));
        is_stopping_on = false;
        JSValue result = JS_Eval(c, source, strlen(source), "again.js", JS_EVAL_TYPE_GLOBAL), steps = JS_GetPropertyStr(c, global, "steps");
        CHECK(JS_IsException(result) && JS_IsUncatchableError(r->current_exception) && JS_VALUE_GET_INT(steps) <= 1);
        is_stopping_on = false;
        JS_FreeValue(c, JS_GetException(c));
        CHECK(contexts[0]->interrupt_counter > 1 && contexts[1]->interrupt_counter > 1);
        JS_FreeValue(c, global);
    }
    JS_FreeContext(contexts[0]);
    JS_FreeContext(contexts[1]);
    JS_FreeRuntime(r);
}

static JSModuleDef *load_stopping_module(JSContext *c, const char *name, void *opaque)
{
    static const char *const modules[][2] = {
        { "m", "stop(); for (let i = 0; i < 9; i++); export default 1" },
        { "waits", "await 0" },
        { "behind", "import 'waits'; stop(); for (let i = 0; i < 9; i++); await 0" },
        { "beside", "import 'waits'; said += 'beside '" },
        { "both", "import 'behind'; import 'beside'" },
        { "endless", "stopLate(); for (;;); export default 1" },
    };
    int at = 0;
    while (strcmp(modules[at][0], name))
        at++;
    const char *source = modules[at][1];
    JSValue code = JS_Eval(c, source, strlen(source), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(code))
        return NULL;
    JSModuleDef *module = JS_VALUE_GET_PTR(code);
    JS_FreeValue(c, code);
    return module;
}

/// The host says once that it wants a stop, inside a function that the engine calls and whose error it would keep, join to another one or give to a
/// promise. A stop is none of these: it comes out at once, and no other function of the script runs behind it.
static void stop_where_errors_are_kept(void)
{
#define STOP "stop(); for (let i = 0; i < 9; i++);"
    static const struct { const char *name, *source; } kept[] = {
        { "Reflect.defineProperty of a typed array", "log(Reflect.defineProperty(new Float64Array(1), 0, { value: { valueOf() { " STOP " return 1 } }, writable: true, enumerable: true, configurable: true }))" },
        { "using before one that throws", "try { using a = { [Symbol.dispose]() { throw 1 } }, b = { [Symbol.dispose]() { " STOP " } } } catch (e) { log(e) }" },
        { "using behind an error", "try { using a = { [Symbol.dispose]() { " STOP " } }; throw 1 } catch (e) { log(e) }" },
        { "await using", "(async () => { await using a = { [Symbol.dispose]() { log('ran') } }, b = { [Symbol.asyncDispose]() { " STOP " } } })().catch(log)" },
        { "a DisposableStack", "const s = new DisposableStack(); s.defer(() => { log('ran'); throw 1 }); s.defer(() => { " STOP " }); try { s.dispose() } catch (e) { log(e) }" },
        { "a DisposableStack behind an error", "const s = new DisposableStack(); s.defer(() => { " STOP " }); s.defer(() => { throw 1 }); try { s.dispose() } catch (e) { log(e) }" },
        { "the first of an AsyncDisposableStack", "const s = new AsyncDisposableStack(); s.defer(() => { log('ran'); throw 1 }); s.defer(() => { " STOP " }); s.disposeAsync().catch(log)" },
        { "the last of an AsyncDisposableStack", "const s = new AsyncDisposableStack(); s.defer(() => { " STOP " }); s.defer(() => { throw 1 }); s.disposeAsync().catch(log)" },
        { "Symbol.asyncDispose of an iterator", "const i = async function* () {}(); i.return = () => { " STOP " }; i[Symbol.asyncDispose]().catch(log)" },
        { "a getter for Symbol.asyncDispose", "const i = async function* () {}(); Object.defineProperty(i, 'return', { get() { " STOP " } }); i[Symbol.asyncDispose]().catch(log)" },
        { "return() of an iterator behind an error", "try { for (const x of { [Symbol.iterator]: () => ({ next: () => ({ value: 1 }), return() { " STOP " return {} } }) }) throw 1 } catch (e) { log(e) }" },
        { "return() inside of another loop", "const it = (f) => ({ [Symbol.iterator]: () => ({ next: () => ({ value: 1 }), return: f }) }); try { for (const x of it(() => { log('outer'); return {} })) { try { for (const y of it(() => { " STOP " })) throw 1 } finally { log('finally') } } } catch (e) { log(e) }" },
        { "return() behind a pattern", "try { const [a = (() => { throw 1 })()] = { [Symbol.iterator]: () => ({ next: () => ({}), return() { " STOP " return {} } }) } } catch (e) { log(e) }" },
        { "return() in a generator", "function* g() { try { for (const x of { [Symbol.iterator]: () => ({ next: () => ({ value: 1 }), return() { " STOP " } }) }) yield x } catch (e) { log(e); yield 2 } } const h = g(); h.next(); try { h.throw(1) } catch (e) { log(e) }" },
        { "import() that nobody waits for", "import('m'); Promise.resolve().then(() => 1).then(() => 1).then(() => 1).then(() => 1).then(() => 1).then(() => 1).then(() => log('later'))" },
        { "import() and finally()", "import('m').finally(() => log('finally'))" },
        { "import() in Promise.allSettled()", "Promise.allSettled([import('m')]).then(() => log('settled'))" },
        { "import() that resolves another promise", "const { promise, resolve } = Promise.withResolvers(); import('m').then(resolve, resolve); promise.then(() => log('resolved'))" },
        { "import() of a module", "import('m').then(log, log)" },
        { "import() of modules behind another one", "import('both').then(log, log)" },
        { "import() and a bound function", "import('m').catch(log.bind(null))" },
        { "import() and a proxy", "import('m').catch(new Proxy(log, {}))" },
        { "import() of a module that never ends", "import('endless').then(log, log)" },
        { "the stack of a SuppressedError", "Error.prepareStackTrace = () => { " STOP " }; const a = { async [Symbol.asyncDispose]() { throw 1 } }; (async () => { await using b = a, c = a, d = a; })().catch(log)" },
    };
#undef STOP
    for (int i = 0; i < countof(kept); i++) {
        JSRuntime *r = JS_NewRuntime();
        JSContext *c = JS_NewContext(r), *ran;
        char source[600];
        JSValue global = JS_GetGlobalObject(c);
        JS_SetModuleLoaderFunc(r, NULL, load_stopping_module, NULL);
        JS_SetInterruptHandler(r, is_wanted_once, NULL);
        JS_SetPropertyStr(c, global, "stop", JS_NewCFunction(c, want_stop, "stop", 0));
        JS_SetPropertyStr(c, global, "stopLate", JS_NewCFunction(c, want_late_stop, "stopLate", 0));
        snprintf(source, sizeof(source), "globalThis.said = ''; { const log = (text) => { said += text + ' ' }; %s }", kept[i].source);
        JSValue result = JS_Eval(c, source, strlen(source), "kept.js", JS_EVAL_TYPE_GLOBAL);
        while (!JS_HasException(c) && JS_ExecutePendingJob(r, &ran) > 0) {
        }
        JSValue error = JS_GetException(c), said = JS_GetPropertyStr(c, global, "said");
        const char *text = JS_ToCString(c, said);
        checks++;
        if (is_stop_wanted || !JS_IsUncatchableError(error) || !text || *text) {
            failures++;
            printf("FAIL %s: %s%s\n", kept[i].name, JS_IsUncatchableError(error) ? "goes on behind the stop, " : "no stop came out, ", text ? text : "?");
        }
        is_stop_wanted = false;
        JS_FreeCString(c, text);
        JS_FreeValue(c, said);
        JS_FreeValue(c, error);
        JS_FreeValue(c, result);
        JS_FreeValue(c, global);
        JS_FreeContext(c);
        JS_FreeRuntime(r);
    }
}

/// Stops the reading of these at every token. The host says it once, and the parser looks ahead and goes back at many places: a stop that one of
/// them forgets leaves it at the wrong token, and what it has misread runs (`(1) - 5` was -6). While a program is read nothing of it may run, and
/// each stop has to come out as one, whoever catches errors. The same once more while an old stop is still pending, as when a host evaluates before
/// it has fetched it: a new one still ends the reading, and without a new one the result is right or the old stop comes out.
static void stop_at_every_token(void)
{
    static const struct { const char *source, *result; } read[] = {
        { "(1) - 5", "-4" },
        { "(8) / 2 / 2", "2" },
        { "(() => 9) - 1; 5", "5" },
        { "globalThis.k = (2) - 1; k", "1" },
        { "(0, eval)('(1) - 5')", "-4" },
        { "eval('(1) - 5')", "-4" },
        { "try { (6) - 5 } catch (e) { 'caught ' + e }", "1" },
        { "try { (0, eval)('(6) - 5') } catch (e) { 'caught ' + e }", "1" },
        { "new Function('a', '{ b } = {}', 'return (a) - 5')(1)", "-4" },
        { "((a, b = 2) => a - b)(1)", "-1" },
        { "(async (a = 1) => a)(), async (4), 7; function async(x) { return x }", "7" },
        { "[(1), [2], { a: (3) }].length - 1", "2" },
        { "let a, b; [a, [b]] = [1, [2]]; a - b", "-1" },
        { "let a, b; ({ a, c: { b = 5 } } = { a: 1, c: {} }); a - b", "-4" },
        { "var { a, c: [b, ...d], ...e } = { a: 1, c: [2, 3], f: 4 }; a - b - d.length - e.f", "-6" },
        { "function f({ a }, [b] = [3], ...{ length }) { 'use strict'.length; return a - b - length } f({ a: 1 })", "-2" },
        { "function f(a) { 'use strict'; return (a) - 5 } f(1)", "-4" },
        { "let s = 0; for (const [a, b] of [[1, 2]]) s = a - b; s", "-1" },
        { "let s = 0; for (let i = (0); i < 3; i++) s -= (i); s", "-3" },
        { "let s = 0; for (let in { a: 1 }) s--; var let; s", "-1" },
        { "let s = 0, a; for ([a] of [[1]]) s -= a; for ({ a } of [{ a: 2 }]) s -= a; s", "-3" },
        { "let using = 9, let_ = 1; using - 5", "4" },
        { "class A { #a = (1); static b = (2); static { this.c = (3) } get [(4)]() { return this.#a } } new A()[4] - A.b - A.c", "-4" },
        { "`${(1) - `${(2)}`}` - 5", "-6" },
        { "((a, b) => a`x${(1)}y`)((t, v) => t.raw.length - v, 0)", "1" },
        { "(/[/)]/.source.length, /a\\/b/g) - 5; (/`${/).source.length - 5", "-2" },
        { "(1, { a: `}${'}'}` }).a.length - 5", "-3" },
        { "a: { (2) - 1; break a } 6 - 5", "1" },
        { "switch ((1) - 1) { case (0): 4 - 5; break; default: 9 }", "-1" },
        { "let f = async function* () { for await (const [a] of [[1]]) yield (a) - 5 }; typeof f().next() + (1)", "object1" },
        { "if ((1) - 1) 8; else (3) - 4", "-1" },
        { "(x => (y => (x) - (y)))(1)(5)", "-4" },
        { "(function (a = (1), { b } = { b: (2) }) { return (a) - (b) })()", "-1" },
        { "(function (a, b = () => a) { var a = 2; return b() })(1) - 5", "-4" },
        { "(0, eval)(\"('\" + 'x'.repeat(5000) + \"', 1) - 5\")", "-4" },
        { "(0, eval)('(/' + 'x'.repeat(5000) + '/, 1) - 5')", "-4" },
    };
    static const char *const modules[] = {
        "export const { a, b: [c] } = { a: (1), b: [2] }; globalThis.ran = 1; export default (a) - 5",
        "globalThis.ran = 1; await (1); export default async (a = 1) => { await using b = null; return (a) - 5 }",
        "globalThis.ran = 1; export default class { a = (1) - 5 } export function f({ a }) { return (a) - 5 }",
    };
    for (int run = 0; run < 2 * countof(read); run++) {
        int i = run / 2;
        bool has_old_stop = run % 2;
        char source[400];
        snprintf(source, sizeof(source), "globalThis.ran = 1; %s", read[i].source);
        JSContext *c = new_dense_context(0);
        JSValue code = JS_Eval(c, source, strlen(source), "read.js", JS_EVAL_FLAG_COMPILE_ONLY);
        int reading = questions, stops = 0;
        CHECK(!JS_IsException(code) && reading > 5);
        JS_FreeValue(c, code);
        free_dense_context(c);
        for (int question = 1;; question++) {
            c = new_dense_context(question);
            if (has_old_stop)
                JS_ThrowInterrupted(c);
            JSValue result = JS_Eval(c, source, strlen(source), "read.js", JS_EVAL_TYPE_GLOBAL);
            JS_SetInterruptHandler(JS_GetRuntime(c), NULL, NULL);
            bool was_asked = questions >= question, is_pending = JS_HasException(c);
            JSValue error = JS_GetException(c);
            const char *text = JS_ToCString(c, JS_IsException(result) ? error : result);
            bool fine = was_asked ? JS_IsException(result) && JS_IsUncatchableError(error) && (question > reading || !has_run(c))
                                  : is_pending == has_old_stop && text && (!strcmp(text, read[i].result) || (has_old_stop && JS_IsException(result) && JS_IsUncatchableError(error)));
            checks++;
            if (!fine) {
                failures++;
                printf("FAIL %s%s, stopped at token %d of %d: %s%s\n", read[i].source, has_old_stop ? " with an old stop" : "", question, reading, text ? text : "?", has_run(c) ? ", and it ran" : "");
            }
            JS_FreeCString(c, text);
            JS_FreeValue(c, error);
            JS_FreeValue(c, result);
            free_dense_context(c);
            stops += was_asked;
            if (!was_asked)
                break;
        }
        CHECK(stops >= reading);
    }
    for (int i = 0; i < countof(modules); i++) {
        for (int question = 1;; question++) {
            JSContext *c = new_dense_context(question);
            JSValue result = JS_Eval(c, modules[i], strlen(modules[i]), "module.js", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
            JS_SetInterruptHandler(JS_GetRuntime(c), NULL, NULL);
            bool was_asked = questions >= question;
            JSValue error = JS_GetException(c);
            CHECK(!has_run(c) && (was_asked ? JS_IsException(result) && JS_IsUncatchableError(error) : !JS_IsException(result)));
            JS_FreeValue(c, error);
            JS_FreeValue(c, result);
            free_dense_context(c);
            if (!was_asked) {
                CHECK(question > 20);
                break;
            }
        }
    }
}

int main(void)
{
    outcomes = mmap(NULL, sizeof(Outcome) * 512, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    const char *only = getenv("LOKMA_DEADLINE_ONLY");
    bool is_about_questions = only && !strcmp(only, "questions");
    int count = is_about_questions ? 0 : read_names(), next = 0, running = 0;
    pid_t processes[512];
    while (next < count || running) {
        while (running < WORKERS && next < count) {
            fflush(stdout);
            processes[next] = fork();
            if (processes[next] < 0) {
                printf("FAIL a process cannot be started: %s\n", strerror(errno));
                return 1;
            }
            if (processes[next] == 0) {
                setitimer(ITIMER_VIRTUAL, &(struct itimerval){ .it_value.tv_sec = NEVER / 1000 }, NULL);
                run_one(next);
                _exit(0);
            }
            next++;
            running++;
        }
        int status, index = 0;
        pid_t done = wait(&status);
        if (done < 0 && errno == EINTR)
            continue;
        if (done < 0) {
            printf("FAIL the processes are lost: %s\n", strerror(errno));
            return 1;
        }
        while (index < next && processes[index] != done)
            index++;
        if (index < next && status != 0) {
            outcomes[index].has_ended = false;
            snprintf(outcomes[index].error, sizeof(outcomes[index].error), WIFSIGNALED(status) ? "(signal %d)" : "(code %d)", WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
        }
        running--;
    }
    for (int i = 0; i < count; i++) {
        Outcome *o = &outcomes[i];
        bool fine = o->has_ended && o->was_stopped && o->late < (strncmp(o->name, "host: ", 6) ? LATE : LATE_OF_HOST);
        checks++;
        if (!fine) {
            failures++;
            printf("FAIL %s: %s, %d ms after the deadline %s\n", o->name, !o->has_ended ? "never stops, or not well" : o->was_stopped ? "stops late" : "is not stopped", o->late, o->error);
        } else if (getenv("LOKMA_DEADLINE_TIMES")) {
            printf("     %4d ms  %s\n", o->late, o->name);
        }
    }
    if (!only || is_about_questions) {
        stop_at_the_questions();
        stop_at_every_token();
        stop_before_a_thrown_error();
        stop_where_errors_are_kept();
        a_context_is_made_whole();
        a_stop_comes_again();
        weak_references_leave_without_a_search();
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}

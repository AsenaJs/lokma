/// The fields of promises, their resolving functions, jobs, iterators behind `for await` and stacks of resources: 4.G1.3.
/// Each field gets a ring that goes only through it, which a collection has to free, and the same ring held from outside, which it has to leave whole.
/// A witness is an object of a class of this test. Its finalizer counts, so nothing of the engine is asked whether something has died.
#include "../../engine/quickjs.c"

static JSClassID witness_class;
static int witnesses_alive;

static void witness_end(JSRuntime *rt, JSValueConst val)
{
    witnesses_alive--;
}

static JSValue witness_new(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JSValue made = JS_NewObjectClass(ctx, witness_class);
    if (!JS_IsException(made))
        witnesses_alive++;
    return made;
}

static JSValue in_context(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JSValue before = JS_GetAsyncContext(JS_GetRuntime(ctx)), result;
    JS_SetAsyncContext(JS_GetRuntime(ctx), JS_DupValue(ctx, argv[0]));
    result = JS_Call(ctx, argv[1], JS_UNDEFINED, 0, NULL);
    JS_SetAsyncContext(JS_GetRuntime(ctx), before);
    return result;
}

static JSValue context_of_now(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    return JS_GetAsyncContext(JS_GetRuntime(ctx));
}

static JSValue collect(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JS_RunGC(JS_GetRuntime(ctx));
    return JS_UNDEFINED;
}

typedef struct Ring {
    const char *field;
    /// Makes the ring around the witness `w` and gives what holds all of it.
    const char *make;
    /// What is asked of `held` later, after a collection. True when everything is still there.
    const char *is_whole;
} Ring;

static const Ring rings[] = {
    { "result of a promise", "const o = { w }; o.p = Promise.resolve(o); return o.p",
      "let r; held.then(v => { r = v }); jobs(); return r.p === held && !!r.w" },
    { "reason of a rejected promise", "const o = { w }; o.p = Promise.reject(o); o.p.catch(() => 0); return o.p",
      "let r; held.catch(v => { r = v }); jobs(); return r.p === held && !!r.w" },
    { "result that a pending promise got late", "let f; const o = { w }, p = new Promise(r => { f = r }); o.p = p; o.then = undefined; f(o); return p",
      "let r; held.then(v => { r = v }); jobs(); return r.p === held && !!r.w" },
    { "handler of a waiting promise", "let f; const p = new Promise(r => { f = r }); p.then(v => { p.seen = [w, v] }); return Object.assign(p, { f })",
      "held.f(3); jobs(); return !!held.seen[0] && held.seen[1] === 3" },
    { "handler of a rejection", "let f; const p = new Promise((_, r) => { f = r }); p.then(() => 0, v => { p.seen = [w, v] }); return Object.assign(p, { f })",
      "held.f(4); jobs(); return !!held.seen[0] && held.seen[1] === 4" },
    { "third handler of a waiting promise", "let f; const p = new Promise(r => { f = r }); p.then(() => 1); p.then(() => 2, () => 3); p.then(v => { p.seen = [w, v] }); return Object.assign(p, { f })",
      "held.f(5); jobs(); return !!held.seen[0] && held.seen[1] === 5" },
    { "promise that then() has made", "const p = new Promise(() => 0); { const q = p.then(() => 0); q.p = p; q.w = w } return p", "return true" },
    { "functions of a class derived from Promise", "class P extends Promise {} const p = new P(() => 0); { const q = p.then(() => 0); q.p = p; q.w = w } return p", "return true" },
    { "async context of a waiting reaction", "let f; const p = new Promise(r => { f = r }), c = { p, w }; inContext(c, () => p.then(() => { p.seen = contextOfNow() })); return Object.assign(p, { f })",
      "held.f(1); jobs(); return held.seen.p === held && !!held.seen.w" },
    { "async context of a function that waits", "let f; const p = new Promise(r => { f = r }), c = { p, w }; inContext(c, () => { (async () => { await p; p.seen = contextOfNow() })() }); return Object.assign(p, { f })",
      "held.f(1); jobs(); return held.seen.p === held && !!held.seen.w" },
    { "function that waits for a promise", "let f; const p = new Promise(r => { f = r }); (async () => { const v = await p; p.seen = [w, v] })(); return Object.assign(p, { f })",
      "held.f(6); jobs(); return !!held.seen[0] && held.seen[1] === 6" },
    { "resolve() that the promise has", "let f; const p = new Promise(r => { f = r }); p.f = f; p.w = w; return f",
      "held(7); return true" },
    { "reject() that the promise has", "let f; const p = new Promise((_, r) => { f = r }); p.f = f; p.w = w; p.catch(() => 0); return f",
      "held(8); jobs(); return true" },
    { "both functions that the promise has", "const { promise: p, resolve, reject } = Promise.withResolvers(); p.both = [resolve, reject]; p.w = w; return p.both",
      "held[0](9); held[1](10); return true" },
    { "iterator behind for await", "const it = { w, [Symbol.iterator]() { return this }, next() { return { value: new Promise(() => 0), done: false } } }; const g = (async function* () { yield* it })(); it.g = g; g.next(); return g",
      "return true" },
    { "next() behind for await", "const it = { [Symbol.iterator]() { return this } }; let g; it.next = Object.assign(() => { delete it.next; return { value: new Promise(() => 0), done: false } }, { w }); g = (async function* () { yield* it })(); it.next.g = g; g.next(); return g",
      "return true" },
    { "value of a DisposableStack", "const s = new DisposableStack(); s.use({ s, w, [Symbol.dispose]() { seen = [this.w, this.s] } }); return s",
      "let s = held; held.dispose(); return !!seen[0] && seen[1] === s" },
    { "method of a DisposableStack", "const s = new DisposableStack(); s.defer(Object.assign(() => { seen = [w, s] }, {})); return s",
      "held.dispose(); return !!seen[0] && seen[1] === held" },
    { "adopted value of a DisposableStack", "const s = new DisposableStack(); s.adopt({ s, w }, v => { seen = [v.w, v.s] }); return s",
      "held.dispose(); return !!seen[0] && seen[1] === held" },
    { "sixth resource of a DisposableStack", "const s = new DisposableStack(); for (let i = 0; i < 5; i++) s.defer(() => { seen.push(i) }); seen = []; s.adopt({ s, w }, v => { seen = [v.w, v.s] }); return s",
      "held.dispose(); return !!seen[0] && seen[1] === held && String(seen.slice(2)) === '4,3,2,1,0'" },
    { "DisposableStack that was moved", "const a = new DisposableStack(); const o = { w }; a.adopt(o, v => { seen = [v.w, v.s] }); const s = a.move(); o.s = s; return s",
      "held.dispose(); return !!seen[0] && seen[1] === held" },
    { "value of an AsyncDisposableStack", "const s = new AsyncDisposableStack(); s.use({ s, w, async [Symbol.asyncDispose]() { seen = [this.w, this.s] } }); return s",
      "held.disposeAsync(); jobs(); return !!seen[0] && seen[1] === held" },
    { "later resources of an AsyncDisposableStack", "const s = new AsyncDisposableStack(); s.adopt({ s, w }, v => { seen.push(!!v.w, v.s === s) }); s.use(null); s.defer(() => { seen = ['first'] }); return s",
      "held.disposeAsync(); collect(); jobs(); return String(seen) === 'first,true,true'" },
};

/// Programs whose answers were written down from the specification, not from a run.
static const struct { const char *name, *code, *answer; } programs[] = {
    { "resolver layout", "const {resolve, reject} = Promise.withResolvers(); return [resolve, reject].map(f => [typeof f, f.length, f.name, Object.getPrototypeOf(f) === Function.prototype])", "function,1,,true,function,1,,true" },
    { "reused await slot", "const l = []; let resolve, reject; const p = new Promise(r => resolve = r), q = new Promise((_, r) => reject = r); (async () => { l.push((await p).v); try { await q } catch (e) { l.push(e.v) } })(); resolve({v: 1}); collect(); jobs(); reject({v: 2}); collect(); jobs(); return l", "1,2" },
    { "order of the handlers", "const l = []; let f; const p = new Promise(r => { f = r }); p.then(() => l.push(1)); (async () => { await p; l.push(2) })(); p.then(() => l.push(3)); f(); l.push(0); jobs(); return l", "0,1,2,3" },
    { "a rejection goes past then()", "const l = []; Promise.reject(1).then(() => l.push('no')).then(() => l.push('no'), v => l.push('yes' + v)); jobs(); return l", "yes1" },
    { "each function settles once", "const l = []; new Promise((a, b) => { a(1); b(2); a(3) }).then(v => l.push(v), v => l.push('no')); jobs(); return l", "1" },
    { "a then() that lets go of everything", "const l = []; let a = Promise.withResolvers(); const { resolve, promise } = a; promise.then(v => l.push(v)); a = null; resolve({ get then() { collect(); return g => g('t') } }); jobs(); return l", "t" },
    { "a promise with itself", "const l = []; const a = Promise.withResolvers(); a.promise.catch(e => l.push(e.name)); a.resolve(a.promise); jobs(); return l", "TypeError" },
    { "for await over promises", "const l = []; (async () => { for await (const v of [Promise.resolve(1), 2, Promise.resolve(3)]) { collect(); l.push(v) } })(); jobs(); return l", "1,2,3" },
    { "return() of an iterator behind for await", "const l = []; const it = { [Symbol.iterator]() { return this }, next: () => ({ value: Promise.reject('r'), done: false }), return() { l.push('closed'); return {} } }; (async () => { try { for await (const v of it); } catch (e) { l.push(e) } })(); jobs(); return l", "closed,r" },
    { "errors of resources", "const s = new DisposableStack(); s.defer(() => { throw 1 }); s.defer(() => { throw 2 }); try { s.dispose() } catch (e) { return [e.name, e.error, e.suppressed] }", "SuppressedError,1,2" },
    { "resources of a stack that was moved", "const l = [], s = new DisposableStack(); s.defer(() => l.push('a')); const t = s.move(); s.dispose(); l.push(s.disposed); t.dispose(); return l", "true,a" },
    { "await of what is no promise", "const l = []; (async () => { l.push(await 1); collect(); l.push(await 'two'); l.push(await undefined) })(); l.push(0); jobs(); return l", "0,1,two," },
    { "a promise with a then() of its own", "const l = [], p = Promise.resolve(1); p.then = f => { l.push('own'); f(2) }; Promise.resolve().then(() => p).then(v => l.push(v)); jobs(); return l", "own,2" },
    { "a promise with a constructor of its own", "const l = [], p = Promise.resolve(1); p.constructor = { [Symbol.species]: function (f) { l.push('species'); f(v => l.push(v), () => 0) } }; p.then(v => v + 1); jobs(); return l", "species,2" },
    { "a promise with another property", "const l = [], p = Promise.resolve(1); p.other = 1; delete p.other; p.more = 2; p.then(v => l.push(v)); p.finally(() => l.push('f')); jobs(); return l", "1,f" },
    { "finally() and all()", "const l = []; Promise.all([1, 2].map(v => Promise.resolve(v).finally(() => l.push('f' + v)))).then(v => l.push(...v)); jobs(); return l", "f1,f2,1,2" },
};

static int wrong;

static void run_jobs(JSContext *ctx)
{
    JSContext *of;
    int ran;
    while ((ran = JS_ExecutePendingJob(JS_GetRuntime(ctx), &of)) > 0)
        ;
    if (ran < 0) {
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        printf("WRONG pending job: %s\n", text ? text : "?");
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, error);
        wrong++;
    }
}

static JSValue jobs(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    run_jobs(ctx);
    return JS_UNDEFINED;
}

static JSValue run(JSContext *ctx, const char *name, const char *code)
{
    JSValue result = JS_Eval(ctx, code, strlen(code), name, JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(result)) {
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        printf("WRONG %s: %s\n", name, text ? text : "?");
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, error);
        wrong++;
    }
    return result;
}

static void check_alive(const char *name, const char *when, int want)
{
    if (witnesses_alive != want) {
        printf("WRONG %s: %d of %d witnesses are alive %s\n", name, witnesses_alive, want, when);
        wrong++;
    }
}

/// One runtime for each question, so that what one leaves behind is not taken for another's. JS_FreeRuntime() stops when an object is left over.
static JSRuntime *open_runtime(JSContext **ctx)
{
    static const JSClassDef witness = { "Witness", .finalizer = witness_end };
    JSRuntime *rt = JS_NewRuntime();
    witness_class = 0;
    JS_NewClassID(rt, &witness_class);
    JS_NewClass(rt, witness_class, &witness);
    *ctx = JS_NewContext(rt);
    JSValue global = JS_GetGlobalObject(*ctx);
    JS_SetPropertyStr(*ctx, global, "witness", JS_NewCFunction(*ctx, witness_new, "witness", 0));
    JS_SetPropertyStr(*ctx, global, "inContext", JS_NewCFunction(*ctx, in_context, "inContext", 2));
    JS_SetPropertyStr(*ctx, global, "contextOfNow", JS_NewCFunction(*ctx, context_of_now, "contextOfNow", 0));
    JS_SetPropertyStr(*ctx, global, "collect", JS_NewCFunction(*ctx, collect, "collect", 0));
    JS_SetPropertyStr(*ctx, global, "jobs", JS_NewCFunction(*ctx, jobs, "jobs", 0));
    JS_FreeValue(*ctx, global);
    witnesses_alive = 0;
    return rt;
}

static void close_runtime(JSRuntime *rt, JSContext *ctx, const char *name)
{
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    check_alive(name, "after the end", 0);
}

static void check_ring(const Ring *ring, bool is_held)
{
    enum { count = 5 };
    char code[4096];
    JSContext *ctx;
    JSRuntime *rt = open_runtime(&ctx);

    snprintf(code, sizeof(code), "var seen = [], all = []; for (let i = 0; i < %d; i++) all.push((w => { %s })(witness())); jobs(); %s", count, ring->make,
             is_held ? "0" : "all = null; seen = null; 0");
    JS_FreeValue(ctx, run(ctx, ring->field, code));
    JS_RunGC(rt);
    run_jobs(ctx);
    JS_RunGC(rt);
    check_alive(ring->field, is_held ? "while the ring is held" : "after the ring was let go", is_held ? count : 0);
    if (is_held) {
        snprintf(code, sizeof(code), "all.every(held => { %s })", ring->is_whole);
        JSValue whole = run(ctx, ring->field, code);
        if (!JS_IsException(whole) && !JS_ToBool(ctx, whole)) {
            printf("WRONG %s: something is missing\n", ring->field);
            wrong++;
        }
        JS_FreeValue(ctx, whole);
        JS_FreeValue(ctx, run(ctx, ring->field, "all = null; seen = null; 0"));
        run_jobs(ctx);
        JS_RunGC(rt);
        check_alive(ring->field, "after the held ring was used and let go", 0);
    }
    close_runtime(rt, ctx, ring->field);
}

static void check_program(const char *name, const char *code, const char *answer)
{
    char whole[4096];
    JSContext *ctx;
    JSRuntime *rt = open_runtime(&ctx);
    snprintf(whole, sizeof(whole), "String((() => { %s })())", code);
    JSValue result = run(ctx, name, whole);
    const char *text = JS_IsException(result) ? NULL : JS_ToCString(ctx, result);
    if (!text || strcmp(text, answer)) {
        printf("WRONG %s: %s instead of %s\n", name, text ? text : "?", answer);
        wrong++;
    }
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, result);
    close_runtime(rt, ctx, name);
}

/// The queue of a runtime that ends with jobs in it, a job whose arguments hold the last reference to a witness while it runs, and one that
/// holds the last reference to its realm. That realm is in a ring with its own functions, so it is given back and can still be used until a collection ends it.
static JSValue job_of_c(JSContext *ctx, int argc, JSValueConst *argv)
{
    JS_RunGC(JS_GetRuntime(ctx));
    check_alive("arguments of a job", "while it runs", argc);
    for (int i = 0; i < argc; i++) {
        if (JS_GetClassID(argv[i]) != witness_class)
            wrong++;
    }
    return JS_NewInt32(ctx, argc);
}

static JSValue job_without_allocation(JSContext *ctx, int argc, JSValueConst *argv)
{
    if (argc != 4096 || JS_VALUE_GET_INT(argv[argc - 1]) != 4095)
        wrong++;
    return JS_UNDEFINED;
}

static void check_jobs(void)
{
    JSContext *ctx, *of;
    JSRuntime *rt = open_runtime(&ctx);
    JSValue large[4096];
    for (int i = 0; i < 4096; i++)
        large[i] = js_int32(i);
    if (JS_EnqueueJob(ctx, job_without_allocation, 4096, (JSValueConst *)large))
        wrong++;
    JS_SetMemoryLimit(rt, 1);
    int ran = JS_ExecutePendingJob(rt, &of);
    JS_SetMemoryLimit(rt, 0);
    if (ran != 1 || of != ctx) {
        printf("WRONG large job: dispatch required an allocation\n");
        JS_FreeValue(ctx, JS_GetException(ctx));
        wrong++;
    }
    JSValue two[2] = { witness_new(ctx, JS_UNDEFINED, 0, NULL), witness_new(ctx, JS_UNDEFINED, 0, NULL) };
    JS_EnqueueJob(ctx, job_of_c, 2, (JSValueConst *)two);
    JS_FreeValue(ctx, two[0]);
    JS_FreeValue(ctx, two[1]);
    if (JS_ExecutePendingJob(rt, &of) != 1 || of != ctx) {
        printf("WRONG job: it did not run in its realm\n");
        wrong++;
    }
    check_alive("arguments of a job", "after it ran", 0);
    JSValue many[12];
    for (int i = 0; i < 12; i++)
        many[i] = witness_new(ctx, JS_UNDEFINED, 0, NULL);
    JS_EnqueueJob(ctx, job_of_c, 12, (JSValueConst *)many);
    for (int i = 0; i < 12; i++)
        JS_FreeValue(ctx, many[i]);
    if (JS_ExecutePendingJob(rt, &of) != 1 || of != ctx)
        wrong++;
    check_alive("large job", "after it ran", 0);
    JS_FreeValue(ctx, run(ctx, "jobs that never run", "for (const w of [witness(), witness()]) { Promise.resolve(w).then(() => w); (async () => { await w; return w })() } 0"));
    check_alive("jobs that never run", "before the end", 2);
    close_runtime(rt, ctx, "jobs that never run");

    rt = JS_NewRuntime();
    ctx = JS_NewContextRaw(rt);
    JS_EnqueueJob(ctx, job_of_c, 0, NULL);
    JS_FreeContext(ctx);
    if (JS_ExecutePendingJob(rt, &of) != 1 || of != ctx) {
        printf("WRONG job: it did not run in the realm that only it held\n");
        wrong++;
    } else {
        JSValue global = JS_GetGlobalObject(of);
        if (!JS_IsObject(global))
            wrong++;
        JS_FreeValue(of, global);
    }
    JS_FreeRuntime(rt);
}

int main(void)
{
    int count = sizeof(rings) / sizeof(*rings), programs_count = sizeof(programs) / sizeof(*programs);
    for (int i = 0; i < count; i++) {
        check_ring(&rings[i], false);
        check_ring(&rings[i], true);
    }
    for (int i = 0; i < programs_count; i++)
        check_program(programs[i].name, programs[i].code, programs[i].answer);
    check_jobs();
    if (wrong)
        printf("%d answers are wrong\n", wrong);
    else
        printf("%d rings let go and held, %d programs, jobs: right\n", count, programs_count);
    return wrong != 0;
}

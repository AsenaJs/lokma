/// The fields of maps, sets, their iterators, registries and boxed values, `core/weak_keys.c`, `core/weak_dead.c` and the door of `doors_texts_today.h`: 4.G1.8 and 4.G1.9.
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

static JSValue collect(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JS_RunGC(JS_GetRuntime(ctx));
    return JS_UNDEFINED;
}

static JSValue alive(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    return JS_NewInt32(ctx, witnesses_alive);
}

typedef struct Ring {
    const char *field;
    /// Makes the ring around the witness `w` and gives what holds all of it.
    const char *make;
    /// What is asked of `held` later, after a collection. True when everything is still there.
    const char *is_whole;
} Ring;

static const Ring rings[] = {
    { "value of an error's stack", "new Error(); const p = Error.prepareStackTrace; const o = { w }; Error.prepareStackTrace = () => o; const e = new Error('x'); e.stack; Error.prepareStackTrace = p; o.e = e; return e", "return held.stack.e === held && !!held.stack.w" },
    { "key of a Map", "const m = new Map([[1, 2]]), k = { w, m }; m.set(k, 5); return m", "const [, [k, v]] = [...held]; return k.m === held && !!k.w && v === 5 && held.get(k) === 5" },
    { "value of a Map", "const m = new Map([[1, 2]]); m.set('a', { w, m }); return m", "const v = held.get('a'); return v.m === held && !!v.w" },
    { "value of a Map that took the place of another", "const m = new Map([['a', { m: 1 }]]); m.set('a', { w, m }); return m", "const v = held.get('a'); return v.m === held && !!v.w && held.size === 1" },
    { "value from getOrInsertComputed()", "const m = new Map(); m.getOrInsertComputed('a', () => ({ w, m })); return m", "return held.get('a').m === held && held.getOrInsert('a', 1).m === held" },
    { "group of Map.groupBy()", "const o = { w }, m = Map.groupBy([o, 1, 2], v => typeof v); o.m = m; return m", "return held.get('object')[0].m === held && held.get('number').length === 2" },
    { "member of a Set", "const s = new Set([1]), k = { w, s }; s.add(k); return s", "const k = [...held][1]; return k.s === held && !!k.w && held.has(k)" },
    { "member of a union", "const k = { w }, s = new Set([k]).union(new Set([1])); k.s = s; return s", "return [...held][0].s === held && held.size === 2" },
    { "member of an intersection", "const k = { w }, s = new Set([k, 2, 3]).intersection(new Set([k, 1])); k.s = s; return s", "return [...held][0].s === held && held.size === 1" },
    { "member of a difference", "const k = { w }, s = new Set([k, 1]).difference(new Set([1, 2, 3])); k.s = s; return s", "return [...held][0].s === held && held.size === 1" },
    { "member of a symmetric difference", "const k = { w }, s = new Set([1]).symmetricDifference(new Set([k, 1])); k.s = s; return s", "return [...held][0].s === held && held.size === 1" },
    { "Map behind an iterator", "const m = new Map([[1, w], [2, 3]]), i = m.entries(); m.i = i; i.next(); return i", "return String(held.next().value) === '2,3' && held.next().done && held.next().done" },
    { "Set behind an iterator that stands on a deleted member", "const s = new Set([1, 2, w]), i = s.values(); s.i = i; i.next(); s.delete(1); return i", "return held.next().value === 2 && !held.next().done && held.next().done" },
    { "value of a WeakMap that holds its key", "const k = { w }, m = new WeakMap([[k, { k }]]); return [k, m]", "return held[1].get(held[0]).k === held[0]" },
    { "value of a WeakMap that holds the map", "const k = { w }, m = new WeakMap(); m.set(k, { m, k }); k.m = m; return k", "const v = held.m.get(held); return v.k === held && v.m === held.m" },
    { "value for a symbol that holds the symbol", "const k = Symbol(), m = new WeakMap(); m.set(k, { k, w }); return [k, m]", "const v = held[1].get(held[0]); return v.k === held[0] && !!v.w" },
    { "value for a symbol that lasts", "const m = new WeakMap(); m.set(Symbol.iterator, { m, w }); return m", "const v = held.get(Symbol.iterator); return v.m === held && !!v.w" },
    { "value of a WeakMap whose key is a value of it", "const m = new WeakMap(), a = { w }, b = {}; m.set(a, b).set(b, { a }); return [a, m]", "const [a, m] = held; return m.get(m.get(a)).a === a" },
    { "function of a registry", "const f = Object.assign(() => 0, { w }), r = new FinalizationRegistry(f); f.r = r; return r", "return held instanceof FinalizationRegistry" },
    { "value that a registry keeps", "const t = {}, r = new FinalizationRegistry(() => 0); r.t = t; r.register(t, { r, w }, t); return r", "return held.unregister(held.t) && !held.unregister(held.t)" },
    { "function of a registry with an entry", "const f = Object.assign(() => 0, { w }), t = {}, r = new FinalizationRegistry(f); r.t = t; r.register(t, 1); f.r = r; return r", "return !held.unregister(held.t)" },
};

/// Programs whose answers were written down from the specification, not from a run.
static const struct { const char *name, *code, *answer; } programs[] = {
    { "order of a Map", "const m = new Map([[3, 'c'], [1, 'a'], [2, 'b']]); m.delete(1); m.set(3, 'x').set(1, 'y'); return [...m].join('|')", "3,x|2,b|1,y" },
    { "keys that are the same", "const m = new Map([[NaN, 1], [-0, 2], ['ab', 3], [10n ** 30n, 4]]); let a = 'a'; a += 'b'; return [m.get(NaN), m.get(0), Object.is([...m.keys()][1], 0), m.get(a), m.get(10n ** 30n), m.get(1.5)]", "1,2,true,3,4," },
    { "Map of a thousand", "const m = new Map(); for (let i = 0; i < 1000; i++) m.set('k' + i, { i }); for (let i = 0; i < 1000; i += 2) m.delete('k' + i); collect(); let s = 0; for (const v of m.values()) s += v.i; return [m.size, s, m.has('k2'), m.get('k999').i]", "500,250000,false,999" },
    { "a value that goes over", "const m = new Map([[1, witness()]]); m.set(1, 0); return [alive(), m.get(1)]", "0,0" },
    { "deleted, cleared", "const m = new Map([[1, witness()], [witness(), 2], [3, 4]]); const n = alive(); m.delete(1); const o = alive(); m.clear(); return [n, o, alive(), m.size]", "2,1,0,0" },
    { "changes under an iterator", "const m = new Map([[1, 1], [2, 2], [3, 3]]), l = []; for (const [k] of m) { l.push(k); m.delete(k); if (k < 3) m.set(k + 10, 0) } return [l, m.size].join('|')", "1,2,3,11,12|0" },
    { "clear under an iterator", "const s = new Set([witness(), witness()]), i = s.values(); i.next(); s.clear(); s.add(7); return [alive(), i.next().value, i.next().done]", "0,7,true" },
    { "clear under forEach", "const m = new Map([[1, witness()], [2, 2]]), l = []; m.forEach((v, k, all) => { l.push(k); if (k === 1) { all.clear(); all.set(9, 9) } }); return l", "1,9" },
    { "a callback that inserts the key", "const m = new Map(); const v = m.getOrInsertComputed('a', () => { m.set('a', 1); return 2 }); return [v, m.get('a'), m.size, m.getOrInsert('b', 3), m.getOrInsert('b', 4)]", "2,2,1,3,3" },
    { "two sets", "const a = new Set([1, 2, 3]), b = new Set([3, 4]); return [a.union(b), a.intersection(b), b.intersection(a), a.difference(b), b.difference(a), a.symmetricDifference(b)].map(s => [...s].join('')).concat(a.isSubsetOf(b), new Set([3]).isSubsetOf(a), a.isSupersetOf(b), a.isDisjointFrom(new Set([5]))).join()", "1234,3,3,12,4,124,false,true,false,true" },
    { "WeakMap", "const m = new WeakMap(), k = {}, s = Symbol(); m.set(k, 1).set(s, 2).set(k, 3); const l = [m.get(k), m.get(s), m.delete(k), m.has(k), m.delete(k)]; try { m.set(1, 1) } catch (e) { l.push(e.name) } try { m.set(Symbol.for('a'), 1) } catch (e) { l.push(e.name) } return l", "3,2,true,false,false,TypeError,TypeError" },
    { "a dead key lets its value go", "const m = new WeakMap(); (() => m.set({}, witness()))(); collect(); return alive()", "0" },
    { "live map and cyclic object key", "const m = new WeakMap(), keep = {}; m.set(keep, 7); let k = {}; m.set(k, { k, w: witness() }); collect(); const n = alive(); k = null; collect(); return [n, alive(), m.get(keep)]", "1,0,7" },
    { "live map and cyclic symbol key", "const m = new WeakMap(), keep = {}; m.set(keep, 7); let k = Symbol(); m.set(k, { k, w: witness() }); collect(); const n = alive(); k = null; collect(); return [n, alive(), m.get(keep)]", "1,0,7" },
    { "live map and cyclic chain", "const m = new WeakMap(), keep = {}; m.set(keep, 7); let a = {}, b = {}; m.set(a, b).set(b, { a, w: witness() }); b = null; collect(); const n = alive(); a = null; collect(); return [n, alive(), m.get(keep)]", "1,0,7" },
    { "keys and values in a chain", "const m = new WeakMap(); (() => { let k = {}; for (let i = 0; i < 50; i++) { const n = i % 2 ? {} : Symbol(); m.set(k, i === 49 ? witness() : n); k = n } })(); collect(); collect(); return alive()", "0" },
    { "WeakSet", "const s = new WeakSet(), k = {}; s.add(k).add(k); const l = [s.has(k), s.delete(k), s.has(k)]; (() => s.add(witness()))(); collect(); return [...l, alive()]", "true,true,false,0" },
    { "FinalizationRegistry", "const l = [], r = new FinalizationRegistry(v => l.push(v)), t = {}; (() => { r.register({}, 'a'); r.register({}, 'b', t); const k = {}; r.register(k, 'c'); r.k = k })(); collect(); jobs(); return [l.sort(), r.unregister(t)].join('|')", "a,b|false" },
    { "unregister()", "const l = [], r = new FinalizationRegistry(v => l.push(v)), t = {}; let o = {}; r.register(o, witness(), t); r.register(o, witness(), t); r.register(o, 'c'); const n = alive(), u = r.unregister(t); const m = alive(); o = null; collect(); jobs(); return [n, u, m, l]", "2,true,0,c" },
    { "boxed values", "const s = Symbol('q'); return [Object(5) + 1, Object('ab').length, Object('ab')[1], Object.keys(Object('ab')), Object(true).valueOf(), Object(10n ** 20n) + 1n, Object(s).valueOf() === s, Object(s).description, new Number(255).toString(16), 'length' in Object('')].join('|')", "6|2|b|0,1|true|100000000000000000001|true|q|ff|true" },
    { "boxed values of another kind", "return [() => Number.prototype.valueOf.call(Object('')), () => String.prototype.valueOf.call(Object(1)), () => Boolean.prototype.valueOf.call(1), () => BigInt.prototype.valueOf.call(1), () => Symbol.prototype.valueOf.call({}), () => Date.prototype.getTime.call({})].map(f => { try { return f() } catch (e) { return e.name } })", "TypeError,TypeError,TypeError,TypeError,TypeError,TypeError" },
    { "Date", "const d = new Date(0); return [d.setTime(1.9), d.getTime(), d.setUTCFullYear(2000), d.setTime(NaN), d.getTime(), d.setUTCHours(1), d.setUTCFullYear(1970), d.toISOString()].join()", "1,1,946684800001,NaN,NaN,NaN,0,1970-01-01T00:00:00.000Z" },
    { "base64 of a text", "return ['', 'a', 'ab', 'abc', '\\xff\\xfe'].map(btoa).concat(atob('YWI='), atob(' YW Jj ').length, atob('')).join()", ",YQ==,YWI=,YWJj,//4=,ab,3," },
    { "base64 that is wrong", "return [() => btoa('\\u0100'), () => atob('a'), () => atob('\\u0100'), () => atob('ab=c')].map(f => { try { return f() } catch (e) { return e.name } })", "InvalidCharacterError,InvalidCharacterError,InvalidCharacterError,InvalidCharacterError" },
    { "base64 of bytes", "const v = new Uint8Array([251, 255, 1, 2]); return [v.toBase64(), v.toBase64({ omitPadding: true }), v.toBase64({ alphabet: 'base64url' }), v.toBase64({ omitPadding: true }).length, v.toHex(), new Uint8Array(0).toBase64(), Uint8Array.fromHex('0a' + 'ff'.repeat(3000)).length, Uint8Array.fromBase64('+/8BAg').join('-')]", "+/8BAg==,+/8BAg,-_8BAg==,6,fbff0102,,3001,251-255-1-2" },
    { "hex of an odd length", "const long = 'ab'.repeat(3000); return ['abc', long + long.slice(1)].map(t => { try { return Uint8Array.fromHex(t).length } catch (e) { return e.name } })", "SyntaxError,SyntaxError" },
    { "JSON with a reviver", "const l = [], see = t => JSON.parse(t, function (k, v, c) { if (c.source !== undefined) l.push(k + '=' + c.source); return v }); const long = 'x'.repeat(9000); see('{\"a\":[1,2.50],\"b\":\"\\u0101\"}'); const o = see('{\"' + long + '\":\"\\u0101\\u0102\",\"c\":3}'); l.push(o[long].length, l.length); return l.map(v => String(v).slice(-9))", "0=1,1=2.50,b=\"\u0101\",xxxx=\"\u0101\u0102\",c=3,2,5" },
    { "JSON of boxed values", "return JSON.stringify({ n: Object(1), s: Object('t'), b: Object(false), d: new Date(0), l: [Object('')] }, null, 1).replaceAll('\\n', '')", "{ \"n\": 1, \"s\": \"t\", \"b\": false, \"d\": \"1970-01-01T00:00:00.000Z\", \"l\": [  \"\" ]}" },
    { "stack of an error", "const p = Error.prepareStackTrace; Error.prepareStackTrace = (e, s) => e.message; const e = new Error('m'); Error.prepareStackTrace = p; return [e.stack, Object.hasOwn(e, 'stack')]", "m,false" },
};

static int wrong;

static void run_jobs(JSContext *ctx)
{
    JSContext *of;
    int ran;
    while ((ran = JS_ExecutePendingJob(JS_GetRuntime(ctx), &of)) > 0)
        ;
    if (ran < 0) {
        JS_FreeValue(of, JS_GetException(of));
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
    JS_NewClassID(rt, &witness_class);
    JS_NewClass(rt, witness_class, &witness);
    *ctx = JS_NewContext(rt);
    JSValue global = JS_GetGlobalObject(*ctx);
    JS_SetPropertyStr(*ctx, global, "witness", JS_NewCFunction(*ctx, witness_new, "witness", 0));
    JS_SetPropertyStr(*ctx, global, "collect", JS_NewCFunction(*ctx, collect, "collect", 0));
    JS_SetPropertyStr(*ctx, global, "alive", JS_NewCFunction(*ctx, alive, "alive", 0));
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
        if (!JS_IsBool(whole) || !JS_ToBool(ctx, whole)) {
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
        printf("WRONG %s: %s instead of %s\n", name, text ? text : "(missing)", answer);
        wrong++;
    }
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, result);
    close_runtime(rt, ctx, name);
}

static void check_weak_ref(void)
{
    JSContext *ctx;
    JSRuntime *rt = open_runtime(&ctx);
    JSValue held = run(ctx, "WeakRef while held", "var ref; (() => { const target = witness(); ref = new WeakRef(target); return ref.deref() === target && alive() === 1 })()");
    if (!JS_IsBool(held) || !JS_ToBool(ctx, held))
        wrong++;
    JS_FreeValue(ctx, held);
    JS_RunGC(rt);
    JSValue released = run(ctx, "WeakRef after collection", "ref.deref() === undefined && alive() === 0");
    if (!JS_IsBool(released) || !JS_ToBool(ctx, released))
        wrong++;
    JS_FreeValue(ctx, released);
    close_runtime(rt, ctx, "WeakRef");
}

/// Fields that hold nothing but texts make no ring. 200 objects with a text of 10,000 letters each have to give their memory back.
static void check_texts(void)
{
    static const char *const makes[] = { "new Map([[text, 1]])", "new Map([[1, text]]).set(1, text + 1)", "new Set([text]).values().next()", "Object(text)", "Object(Symbol(text))",
        "new WeakMap([[{}, text]])", "new WeakMap([[Symbol(), text]])", "new FinalizationRegistry(() => 0).register({}, text)", "btoa(text)", "atob(btoa(text))", "Object(BigInt('1'.repeat(3000)))" };
    for (int i = 0; i < sizeof(makes) / sizeof(*makes); i++) {
        char code[512];
        JSContext *ctx;
        JSRuntime *rt = open_runtime(&ctx);
        JSMemoryUsage before, after;
        snprintf(code, sizeof(code), "for (let i = 0; i < 200; i++) { const text = 'ab'.repeat(5000) + i; %s } 0", makes[i]);
        JS_FreeValue(ctx, run(ctx, makes[i], code));
        JS_RunGC(rt);
        JS_ComputeMemoryUsage(rt, &before);
        JS_FreeValue(ctx, run(ctx, makes[i], code));
        JS_RunGC(rt);
        JS_ComputeMemoryUsage(rt, &after);
        if (after.malloc_size > before.malloc_size + 200000) {
            printf("WRONG %s: %lld bytes are left\n", makes[i], (long long)(after.malloc_size - before.malloc_size));
            wrong++;
        }
        close_runtime(rt, ctx, makes[i]);
    }
}

/// js_value_text_is_wide() for a plain text, a rope and a number. No program sees the answer, only the memory of what JSON.parse() makes. And js_weak_record_begin(), which only the host calls.
static void check_doors(void)
{
    static const struct { const char *code; int tag; bool is_wide; } texts[] = {
        { "'abc'", JS_TAG_STRING, false }, { "'\\u0101bc'", JS_TAG_STRING, true }, { "7", JS_TAG_INT, false },
        { "'a'.repeat(9000) + 'b'.repeat(9000)", JS_TAG_STRING_ROPE, false }, { "'a'.repeat(9000) + '\\u0101'.repeat(9000)", JS_TAG_STRING_ROPE, true },
    };
    JSContext *ctx;
    JSRuntime *rt = open_runtime(&ctx);
    for (int i = 0; i < sizeof(texts) / sizeof(*texts); i++) {
        JSValue v = run(ctx, "a text", texts[i].code);
        if (JS_VALUE_GET_TAG(v) != texts[i].tag || js_value_text_is_wide(v) != texts[i].is_wide) {
            printf("WRONG js_value_text_is_wide(%s)\n", texts[i].code);
            wrong++;
        }
        JS_FreeValue(ctx, v);
    }
    static const char *const targets[] = { "witness()", "Symbol()" };
    for (int i = 0; i < 2; i++) {
        JSMapState map = { 0 };
        JSMapRecord *record = NULL;
        JSValue target = run(ctx, "a target", targets[i]);
        js_weak_record_begin(rt, &map, &record, target, JS_UNDEFINED);
        js_weak_record_hold(record, run(ctx, "what goes with it", "witness()"));
        JS_RunGC(rt);
        check_alive(targets[i], "while the target is held", 2 - i);
        if (!record)
            printf("WRONG the record of %s is gone too early\n", targets[i]), wrong++;
        JS_FreeValue(ctx, target);
        JS_RunGC(rt);
        check_alive(targets[i], "after the target was let go", 0);
        if (record)
            printf("WRONG the record of %s is still there\n", targets[i]), wrong++;
    }
    close_runtime(rt, ctx, "doors");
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
    check_weak_ref();
    check_texts();
    check_doors();
    if (wrong)
        printf("%d answers are wrong\n", wrong);
    else
        printf("%d rings let go and held, %d programs, WeakRef, texts, doors: right\n", count, programs_count);
    return wrong != 0;
}

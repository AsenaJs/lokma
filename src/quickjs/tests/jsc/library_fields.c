/// The fields of bound functions, call sites, DOMExceptions, iterators and views, and the doors of `doors_objects_today.h` and `doors_lists_today.h`: 4.G1.2 and 4.G1.7.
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
    { "function that was bound", "const f = Object.assign(function () { return this.v }, { w }), b = f.bind({ v: 1 }); f.b = b; return b", "return held() === 1" },
    { "this of a bound function", "const o = { w }, b = (function () { return this }).bind(o); o.b = b; return b", "const o = held(); return o.b === held && !!o.w" },
    { "first argument of a bound function", "const o = { w }, b = ((a, c) => [a, c]).bind(null, o, 2); o.b = b; return b", "const [a, c] = held(); return a.b === held && !!a.w && c === 2" },
    { "last argument of a bound function", "const o = { w }, b = ((...all) => all).bind(null, 1, 2, 3, o); o.b = b; return b", "const all = held(5); return all.length === 5 && all[3].b === held && !!all[3].w && all[4] === 5" },
    { "function of a call site", "new Error(); const f = Object.assign(function f() { const p = Error.prepareStackTrace; Error.prepareStackTrace = (e, sites) => sites; const s = new Error('x').stack; Error.prepareStackTrace = p; return s }, { w }); f.sites = f(); return f.sites",
      "const f = held[0].getFunction(); return f.sites === held && !!f.w && held[0].getFunctionName() === 'f' && typeof held[0].getFileName() === 'string'" },
    { "list of an iterator", "const l = [1, w], i = l.values(); l.i = i; i.next(); return i", "const n = held.next(); return !!n.value && !n.done && held.next().done && held.next().done" },
    { "view of an iterator", "const v = new Uint8Array(3), i = v.entries(); v.i = i; v.w = w; return i", "return [...held].length === 3" },
    { "iterator behind Iterator.from()", "const it = { w, next() { return { value: this, done: false } } }, i = Iterator.from(it); it.i = i; return i", "const v = held.next().value; return v.i === held && !!v.w" },
    { "next() behind Iterator.from()", "const it = { next: Object.assign(() => ({ value: 4, done: false }), { w }) }, i = Iterator.from(it); it.next.i = i; delete it.next; return i", "return held.next().value === 4" },
    { "object that concat() will open", "const o = { w, [Symbol.iterator]() { return [this][Symbol.iterator]() } }, i = Iterator.concat([1], o); o.i = i; return i",
      "const [a, b] = [...held]; return a === 1 && b.i === held && !!b.w" },
    { "method that concat() will call", "const o = { [Symbol.iterator]: Object.assign(() => [5].values(), { w }) }, i = Iterator.concat([1], o); o[Symbol.iterator].i = i; delete o[Symbol.iterator]; return i",
      "return String([...held]) === '1,5'" },
    { "iterator that concat() has open", "const it = { w, n: 0, next() { return { value: this, done: this.n++ > 1 } } }, source = { it, [Symbol.iterator]() { return this.it } }, i = Iterator.concat(source); it.i = i; i.next(); delete source.it; return i",
      "const v = held.next().value; return v.i === held && !!v.w && held.next().done" },
    { "next() that concat() has kept", "const it = { n: 0, next: Object.assign(function () { return { value: 6, done: this.n++ > 1 } }, { w }) }, i = Iterator.concat({ [Symbol.iterator]: () => it }); it.next.i = i; i.next(); delete it.next; return i",
      "return held.next().value === 6 && held.next().done" },
    { "iterator behind a helper", "const it = { __proto__: Iterator.prototype, w, next() { return { value: this, done: false } } }, i = it.take(3); it.i = i; return i", "const v = held.next().value; return v.i === held && !!v.w" },
    { "next() behind a helper", "const it = { __proto__: Iterator.prototype, next: Object.assign(() => ({ value: 7, done: false }), { w }) }, i = it.drop(1); it.next.i = i; delete it.next; return i", "return held.next().value === 7" },
    { "function of a helper", "const f = Object.assign(v => v + 1, { w }), i = [1, 2].values().map(f); f.i = i; return i", "return String([...held]) === '2,3'" },
    { "inner iterator of flatMap()", "let l = [1, w]; const i = [0].values().flatMap(() => l); l.i = i; i.next(); l = null; return i", "return !!held.next().value && held.next().done" },
    { "values that windows() has collected", "const source = { __proto__: Iterator.prototype, n: 0, next() { const n = ++this.n, value = n === 2 ? this.item : n; if (n === 2) delete this.item; return { value, done: n > 4 } } }; const i = source.windows(3); source.item = { w, i }; i.next(); return i",
      "const a = held.next().value; return a.length === 3 && a[0].i === held && !!a[0].w && a[1] === 3 && a[2] === 4 && held.next().done" },
    { "memory of a view", "const v = new Uint8Array(8); v.buffer.v = v; v.buffer.w = w; return v", "return held.buffer.v === held && !!held.buffer.w && held.length === 8" },
    { "memory of a DataView", "const v = new DataView(new ArrayBuffer(8)); v.buffer.v = v; v.buffer.w = w; return v", "return held.buffer.v === held && !!held.buffer.w && held.byteLength === 8" },
};

/// Programs whose answers were written down from the specification, not from a run.
static const struct { const char *name, *code, *answer; } programs[] = {
    { "symbol retains separate text", "const s = ['wide', 'Ω'].join(''), k = Symbol.for(s); collect(); return [typeof s, s, String(k), String(Symbol()), String(Symbol('')), k.description]", "string,wideΩ,Symbol(wideΩ),Symbol(),Symbol(),wideΩ" },
    { "symbol keys stay strings", "const key = Symbol.for('wide-Ω'), obj = { [key]() {}, [Symbol.iterator]() {} }; collect(); return [typeof key, typeof key.description, key.description, Symbol.keyFor(key), obj[key].name, obj[Symbol.iterator].name]", "symbol,string,wide-Ω,wide-Ω,[wide-Ω],[Symbol.iterator]" },
    { "packed numbers and booleans", "const m = new Map([[true,1],[1,2],[1n,3],[false,4],[0,5]]); return [m.size, m.get(true), m.get(1), m.get(1n), m.get(false), m.get(-0), +null, BigInt(true), BigInt(false), true + 2, false == 0]", "5,1,2,3,4,5,0,1,0,3,true" },
    { "noncanonical NaNs remain numbers", "const raw = new BigUint64Array([0xfffe000000001000n,0xffffffffffffffffn,0xfffc000000000007n]), a = new Float64Array(raw.buffer), d = new DataView(raw.buffer); return [a[0], a.at(1), d.getFloat64(16,true), ...a].every(x => typeof x === 'number' && Number.isNaN(x))", "true" },
    { "properties beyond inline storage", "const make = v => ({a:v,b:2,c:3,d:4,e:5,f:6,g:7,h:8,i:9,j:10,k:11,l:v}); const first = make(witness()), second = make(witness()); collect(); return [alive(), first.a === first.l, second.a === second.l, first.l !== second.l, second.k]", "2,true,true,true,11" },
    { "iterator resumes after exception", "function* g() { try { yield 1; throw 2 } catch (v) { yield v } finally { yield 3 } } const out = []; for (const x of [4,5,6]) { collect(); out.push(x) } return [...g(),...out]", "1,2,3,4,5,6" },
    { "push and pop", "const l = []; for (let i = 0; i < 40; i++) l.push(i, 'x' + i); let s = 0; for (let i = 0; i < 38; i++) { l.pop(); s += l.pop() } return [s, l.length, ...l]", "779,4,0,x0,1,x1" },
    { "empty push on empty array", "const a = []; return [a.push(), a.length, 0 in a]", "0,0,false" },
    { "push of nothing", "const l = [1]; return [l.push(), l.length]", "1,1" },
    { "push behind a longer length", "const l = [1]; l.length = 3; l.push(2); return [l.length, 1 in l, l[3]]", "4,false,2" },
    { "push to a list that may not change its length", "const l = Object.defineProperty([1], 'length', { writable: false }); try { l.push(2) } catch (e) { return [e.name, l.length, 1 in l] }", "TypeError,1,false" },
    { "push past a setter of the prototype", "const l = [0]; let seen; Object.defineProperty(Array.prototype, 1, { set(v) { seen = v }, configurable: true }); l.push(5); delete Array.prototype[1]; return [seen, l.length, 1 in l]", "5,2,false" },
    { "shift", "const l = ['a', 'b', 'c']; const a = l.shift(); return [a, l.length, ...l, l.shift(), l.shift(), l.shift(), l.length]", "a,2,b,c,b,c,,0" },
    { "pop of a list with a longer length", "const l = [1, 2]; l.length = 4; return [l.pop(), l.length, l.pop(), l.pop(), l.length]", ",3,,2,1" },
    { "reverse", "return [[], ['a'], ['a', 'b'], ['a', 'b', 'c'], ['a', 'b', 'c', 'd']].map(l => l.reverse().join('')).join()", ",a,ba,cba,dcba" },
    { "map", "const l = ['a', 'b', 'c']; return [l.map((v, i, all) => v + i + (all === l)), new Array(3).map(() => 1).length, [].map(() => 1).length].join()", "a0true,b1true,c2true,3,0" },
    { "map of a list that gets shorter", "const l = [{}, {}, {}, {}]; const m = l.map((v, i) => { if (i === 1) { l.length = 1; collect() } return i }); return [m.length, 0 in m, 1 in m, 2 in m]", "4,true,true,false" },
    { "map of an object like a list", "return Array.prototype.map.call({ length: 3, 0: 'a', 2: 'c' }, v => v + v)", "aa,,cc" },
    { "map with a species", "class L extends Array {} const l = L.from([1, 2]); return [l.map(v => v) instanceof L, l.slice() instanceof L, l.concat([3]).length]", "true,true,3" },
    { "species that a program changed", "const l = [1, 2]; l.constructor = { [Symbol.species]: function (n) { this.made = n } }; return [l.map(v => v * 2).made, l.filter(v => v > 1)[0]]", "2,2" },
    { "reduce, filter, every", "const l = [1, 2, 3, 4]; return [l.reduce((a, b) => a + b), l.reduceRight((a, b) => a + '-' + b), l.filter(v => v % 2), l.every(v => v < 5), l.some(v => v > 4)]", "10,4-3-2-1,1,3,true,false" },
    { "search", "const l = [NaN, 'a', 2, 'a']; return [l.includes(NaN), l.indexOf(NaN), l.indexOf('a'), l.lastIndexOf('a'), l.lastIndexOf('b')]", "true,-1,1,3,-1" },
    { "copies", "const l = [3, 1, 2]; return [l.with(0, 9), l.toReversed(), l.toSorted(), l.toSpliced(1, 1, 7, 8), l].join('|')", "9,1,2|2,1,3|1,2,3|3,7,8,2|3,1,2" },
    { "sort by text", "return ['b', 10, 'a', undefined, 9, 'ab'].sort()", "10,9,a,ab,b," },
    { "join of one text", "return [['x'].join('-'), [5].join('-'), Object.assign(['x'], { length: 2 }).join('-')].join()", "x,5,x-" },
    { "length of a new list", "const l = new Array(3), a = new Array(2 ** 32 - 1); return [l.length, 0 in l, a.length, new Array(3, 4).length, new Array('3').length]", "3,false,4294967295,2,1" },
    { "splice that changes the length", "const l = [1, 2, 3, 4, 5]; const cut = l.splice(1, 2); l.splice(1, 0, 'a', 'b', 'c'); return [cut, l.length, l].join('|')", "2,3|6|1,a,b,c,4,5" },
    { "symbol registry membership and descriptions", "const local = Symbol('Ω'), global = Symbol.for('Ω'), empty = Symbol.for(''); const key = Symbol.keyFor(global); collect(); return key === 'Ω' && Symbol.for(key) === global && Symbol.keyFor(local) === undefined && Symbol.keyFor(Symbol.iterator) === undefined && Symbol.keyFor(empty) === '' && empty.description === '' && Symbol().description === undefined && Symbol('').description === ''", "true" },
    { "symbol registry rejects non-symbols", "for (const value of [undefined, 'x', Object(Symbol.for('x'))]) { try { Symbol.keyFor(value); return false } catch (e) { if (!(e instanceof TypeError)) return false } } return true", "true" },
    { "names in order", "const o = { b: 1, 2: 'two', a: 2, 1: 'one' }; delete o.b; o.b = 3; Object.defineProperty(o, 'h', { value: 0 }); o[Symbol()] = 1; return [Object.keys(o), Object.values(o), Object.entries(o)].join('|')", "1,2,a,b|one,two,2,3|1,one,2,two,a,2,b,3" },
    { "names of an object that lost all", "const o = { a: 1, b: 2 }; delete o.a; delete o.b; return [Object.keys(o).length, Object.values(o).length, Object.entries(o).length]", "0,0,0" },
    { "300 names, every third deleted", "const o = {}; for (let i = 0; i < 300; i++) o['k' + i] = i; for (let i = 0; i < 300; i += 3) delete o['k' + i]; const v = Object.values(o); return [v.length, v[0], v[199], Object.keys(o)[100], v.reduce((a, b) => a + b)]", "200,1,299,k151,30000" },
    { "values of getters", "const l = [], o = { a: 1, get b() { l.push('b'); return 2 } }; return [Object.values(o), l, Object.keys(o)].join('|')", "1,2|b|a,b" },
    { "own names", "const s = Symbol(), o = { a: undefined, [s]: 1, get g() { throw 1 } }; return [o.hasOwnProperty('a'), Object.hasOwn(o, s), Object.hasOwn(o, 'g'), Object.hasOwn(o, 'toString'), Object.hasOwn(o, Symbol()), o.hasOwnProperty('b')]", "true,true,true,false,false,false" },
    { "bound functions", "const f = function (a, b, c) {}, b = f.bind(null, 1), c = (class K {}).bind(null); return [b.length, b.name, f.bind(null, 1, 2, 3, 4).length, new c() instanceof c, b.hasOwnProperty('prototype'), Object.keys(b).length]", "2,bound f,0,true,false,0" },
    { "bound function with its own name and length", "const f = Object.defineProperties(() => 0, { name: { value: 5 }, length: { value: 2.7 } }), b = f.bind(); return [b.name === 'bound ', b.length]", "true,2" },
    { "bound function of another prototype", "const f = Object.setPrototypeOf(function g(a) { return a }, { __proto__: Function.prototype, x: 1 }), b = Function.prototype.bind.call(f, null, 4); return [b.x, b.name, b.length, b()]", "1,bound g,0,4" },
    { "constructor of a bound function", "function P(a, b) { this.s = a + b; this.t = new.target === P } const B = P.bind({}, 'a'); const o = new B('b'); return [o.s, o.t, o instanceof P, o instanceof B]", "ab,true,true,true" },
    { "kinds of objects", "return [[], () => 0, new Date(0), /a/, new Error(), Object(1), Object(''), Object(true), (function () { return arguments })(), {}].map(v => ({}).toString.call(v).slice(8, -1))", "Array,Function,Date,RegExp,Error,Number,String,Boolean,Arguments,Object" },
    { "DOMException", "const e = new DOMException('m', 'DataCloneError'), d = new DOMException(); return [e.name, e.message, e.code, d.name, d.message, d.code, e instanceof Error]", "DataCloneError,m,25,Error,,0,true" },
    { "chunks and windows", "const l = [1, 2, 3, 4, 5]; return [[...l.values().chunks(2)].join('|'), [...l.values().windows(3)].join('|'), [...[1].values().windows(3, 'allow-partial')].join('|')]", "1,2|3,4|5,1,2,3|2,3,4|3,4,5,1" },
    { "chunks retains a buffered object until failure", "let buffered, error; const it = { __proto__: Iterator.prototype, n: 0, next() { if (!this.n++) return { value: Object.assign(witness(), { it }), done: false }; collect(); buffered = alive(); throw 17 } }.chunks(2); try { it.next() } catch (e) { error = e } collect(); return [buffered, error, alive(), it.next().done]", "1,17,0,true" },
    { "chunks keep transferred objects", "let it = Array.from({ length: 21 }, (_, i) => Object.assign(witness(), { i })).values().chunks(12); const a = it.next().value, b = it.next().value; it = null; collect(); return [alive(), a.length, a[11].i, b.length, b[0].i, b[8].i]", "21,12,11,9,12,20" },
    { "overlapping windows keep distinct arrays", "let it = Array.from({ length: 11 }, witness).values().windows(10); const a = it.next().value, b = it.next().value; it.return(); it = null; collect(); return [alive(), a[1] === b[0], a[9] === b[8], a[0] !== b[9]]", "11,true,true,true" },
    { "partial window retains its values", "let it = Array.from({ length: 9 }, witness).values().windows(12, 'allow-partial'); const a = it.next().value; collect(); return [it.next().done, alive(), a.length, a[0] !== a[8]]", "true,9,9,true" },
    { "only first settlement counts", "class P extends Promise { static resolve(v) { return { then(f) { f(v); collect(); f(0) } } } } let result; P.all([7,8,9]).then(v => result = v); jobs(); return result", "7,8,9" },
    { "revocation is persistent", "const {proxy,revoke} = Proxy.revocable({x: 42}, {}); const x = proxy.x; revoke(); collect(); revoke(); try { return proxy.x } catch(e) { return [x,e.name] }", "42,TypeError" },
    { "revoker releases proxy", "const revoke = Proxy.revocable(witness(), {}).revoke; collect(); const before = alive(); revoke(); collect(); const after = alive(); revoke(); return [before, after]", "1,0" },
    { "values that left the window", "const it = { __proto__: Iterator.prototype, next() { return { value: witness(), done: false } } }.windows(2); it.next(); it.next(); it.next(); collect(); const held = alive(); it.return(); collect(); return [held, alive()]", "2,0" },
    { "concat() with an object that is none", "let e; try { Iterator.concat([1], [2], 3) } catch (x) { e = x } return e.name", "TypeError" },
    { "concat() that is ended early", "const l = []; const o = { [Symbol.iterator]: () => ({ next: () => ({ value: 1, done: false }), return() { l.push('closed'); return {} } }) }; const i = Iterator.concat(o, o); i.next(); i.return(); return [l, i.next().done]", "closed,true" },
    { "flatMap() that is ended early", "const l = []; const inner = { [Symbol.iterator]() { return this }, next: () => ({ value: 1, done: false }), return() { l.push('inner'); return {} } }; const i = [1].values().flatMap(() => inner); i.next(); i.return(); return [l, i.next().done]", "inner,true" },
    { "fill and sort of views", "return [Uint8Array, Uint16Array, Uint32Array, Float64Array].map(V => { const v = new V(5); v.fill(7, 1, 3); v[4] = 1; return [v.toSorted(), v.sort((a, b) => b - a)].join('/') }).join('|')", "0,0,1,7,7/7,7,1,0,0|0,0,1,7,7/7,7,1,0,0|0,0,1,7,7/7,7,1,0,0|0,0,1,7,7/7,7,1,0,0" },
    { "views of a buffer that changes", "const b = new ArrayBuffer(8, { maxByteLength: 16 }), all = new Uint16Array(b), two = new Uint8Array(b, 6, 2), d = new DataView(b, 4); const l = [all.length, two.length, d.byteLength]; b.resize(16); l.push(all.length, two.length, d.byteLength); b.resize(7); l.push(all.length, two.length, d.byteLength); return l", "4,2,4,8,2,12,3,0,3" },
    { "views of a buffer that is gone", "const b = new ArrayBuffer(8), v = new Uint8Array(b); v.fill(1); const c = b.transfer(); return [v.length, v[0], v.byteOffset, new Uint8Array(c).join('')]", "0,,0,11111111" },
    { "names of views", "return [new Uint8ClampedArray(1), new BigInt64Array(1), new Float32Array(1)].map(v => v[Symbol.toStringTag])", "Uint8ClampedArray,BigInt64Array,Float32Array" },
    { "iterator of a text", "return [...'a\\u{1f600}b'].map(c => c.length)", "1,2,1" },
};

static int wrong;

static void run_jobs(JSContext *ctx)
{
    JSContext *of;
    int ran;
    while ((ran = JS_ExecutePendingJob(JS_GetRuntime(ctx), &of)) > 0)
        ;
    if (ran < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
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
    if (!*ctx) {
        fprintf(stderr, "Cannot create test context\n");
        JS_FreeRuntime(rt);
        exit(1);
    }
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
    if (!JS_IsException(result) && !text) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        printf("WRONG %s: cannot convert result to text\n", name);
        wrong++;
    } else if (text && strcmp(text, answer)) {
        printf("WRONG %s: %s instead of %s\n", name, text, answer);
        wrong++;
    }
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, result);
    close_runtime(rt, ctx, name);
}

/// Fields that hold nothing but texts make no ring. 200 objects with a text of 10,000 letters each have to give their memory back.
static void check_texts(void)
{
    static const char *const makes[] = { "new DOMException(text, 'x')", "new DOMException('x', text)", "text[Symbol.iterator]()", "(function () {}).bind(text)" };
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

static int callbacks;

static JSValue check_captures(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int count, JSValueConst *data)
{
    callbacks++;
    JS_RunGC(JS_GetRuntime(ctx));
    if (argc != 1 || !JS_IsUndefined(argv[1]))
        wrong++;
    for (int i = 0; i + 1 < count; i++) {
        if (!JS_IsNumber(data[i]) || JS_VALUE_GET_INT(data[i]) != i)
            wrong++;
    }
    if (!count)
        return JS_TRUE;
    if (callbacks == 1) {
        if (!JS_IsObject(data[count - 1]))
            wrong++;
        js_own_data_set(ctx, data, count - 1, argv[0]);
        JS_RunGC(JS_GetRuntime(ctx));
    }
    return js_dup(data[count - 1]);
}

static JSValueConst *outer_captures;

static JSValue check_nested(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    if (outer_captures) {
        if (outer_captures == data || JS_VALUE_GET_INT(data[256]) != 256)
            wrong++;
        return JS_TRUE;
    }
    outer_captures = data;
    JSRuntime *rt = JS_GetRuntime(ctx);
    JSValueConst fn = rt->current_stack_frame->cur_func;
    JSValue failed = JS_Call(ctx, fn, JS_UNDEFINED, 0, NULL);
    if (!JS_IsException(failed) || !JS_HasException(ctx))
        wrong++;
    JS_FreeValue(ctx, failed);
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_SetMemoryLimit(rt, 0);
    JSValue result = JS_Call(ctx, fn, JS_UNDEFINED, 0, NULL);
    outer_captures = NULL;
    return result;
}

static void check_reentry(void)
{
    JSContext *ctx;
    JSRuntime *rt = open_runtime(&ctx);
    JSValue data[257];
    for (int i = 0; i < 257; i++)
        data[i] = js_int32(i);
    JSValue fn = JS_NewCFunctionData(ctx, check_nested, 0, 0, 257, data);
    for (int i = 0; i < 2; i++) {
        JS_SetMemoryLimit(rt, 1);
        JSValue result = JS_Call(ctx, fn, JS_UNDEFINED, 0, NULL);
        JS_SetMemoryLimit(rt, 0);
        if (!JS_IsBool(result) || !JS_ToBool(ctx, result))
            wrong++;
        JS_FreeValue(ctx, result);
    }
    JS_FreeValue(ctx, fn);
    close_runtime(rt, ctx, "nested captures");
}

static void check_callback(int count)
{
    JSContext *ctx;
    JSRuntime *rt = open_runtime(&ctx);
    JSValue data[257];
    for (int i = 0; i + 1 < count; i++)
        data[i] = JS_NewInt32(ctx, i);
    if (count)
        data[count - 1] = witness_new(ctx, JS_UNDEFINED, 0, NULL);
    JSValue fn = JS_NewCFunctionData(ctx, check_captures, 2, count, count, data);
    if (count)
        JS_FreeValue(ctx, data[count - 1]);
    callbacks = 0;
    JSValue arg = JS_NewInt32(ctx, 42);
    JS_RunGC(rt);
    check_alive("captures", "before callback", count != 0);
    for (int i = 0; i < 2; i++) {
        JSValue result = JS_Call(ctx, fn, JS_UNDEFINED, 1, &arg);
        if (count ? !JS_IsNumber(result) || JS_VALUE_GET_INT(result) != 42 : !JS_ToBool(ctx, result))
            wrong++;
        JS_FreeValue(ctx, result);
        arg = JS_UNDEFINED;
    }
    if (callbacks != 2)
        wrong++;
    check_alive("captures", "after replacement", 0);
    JS_FreeValue(ctx, fn);
    close_runtime(rt, ctx, "captures");
}

int main(void)
{
    int index = 1;
    JSValue cursor = JS_MKVAL(JS_TAG_UNINITIALIZED, index++);
    if (index != 2 || JS_VALUE_GET_PAYLOAD(cursor) != 1)
        wrong++;
    JSContext *ctx;
    JSRuntime *rt = open_runtime(&ctx);
    JSValue key = run(ctx, "key", "globalThis.k = Symbol.for('registry-Ω'); Symbol.keyFor(k)");
    JSValue description = run(ctx, "description", "collect(); k.description");
    JSValue again = run(ctx, "again", "Symbol.keyFor(k)");
    if (!JS_IsString(key) || !JS_IsString(description) || !JS_IsString(again) ||
        JS_VALUE_GET_PTR(key) != JS_VALUE_GET_PTR(description) || JS_VALUE_GET_PTR(key) != JS_VALUE_GET_PTR(again))
        wrong++;
    JS_FreeValue(ctx, again);
    JS_FreeValue(ctx, description);
    JS_FreeValue(ctx, key);
    JSValue first = run(ctx, "first", "Symbol.iterator.description");
    JSValue second = run(ctx, "second", "collect(); Symbol.iterator.description");
    if (!JS_IsString(first) || !JS_IsString(second) || JS_VALUE_GET_PTR(first) != JS_VALUE_GET_PTR(second))
        wrong++;
    JS_FreeValue(ctx, second);
    JS_FreeValue(ctx, first);
    close_runtime(rt, ctx, "registry");
    check_reentry();
    const int lengths[] = { 0, 1, 8, 9, 257 };
    for (size_t i = 0; i < countof(lengths); i++)
        check_callback(lengths[i]);
    int count = sizeof(rings) / sizeof(*rings), programs_count = sizeof(programs) / sizeof(*programs);
    for (int i = 0; i < count; i++) {
        check_ring(&rings[i], false);
        check_ring(&rings[i], true);
    }
    for (int i = 0; i < programs_count; i++)
        check_program(programs[i].name, programs[i].code, programs[i].answer);
    check_texts();
    if (wrong)
        printf("%d answers are wrong\n", wrong);
    else
        printf("%d rings let go and held, %d programs, texts: right\n", count, programs_count);
    return wrong != 0;
}

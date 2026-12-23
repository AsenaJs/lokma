#include "harness.h"
#include "../glue/language.c"

static int realms_made;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void define_shadow_realm(JSContext *realm)
{
    size_t mark = lk_scope_open(runtime);
    JSValue global = JS_GetGlobalObject(realm);
    JS_SetPropertyStr(realm, global, "ShadowRealm", lk_dup(lk_shadow_realm_constructor(realm)));
    JS_FreeValue(realm, global);
    lk_scope_close(runtime, mark);
}

JSContext *lk_realm_create_shadow(JSContext *from)
{
    JSContext *realm = lk_context_create(from->rt, lk_context(from)->bun_vm);
    realms_made++;
    define_shadow_realm(realm);
    return realm;
}

LkValue LK_JS_CALL BunObject_getter_main(JSContext *context)
{
    return lk_own(context, JS_NewString(context, "/project/main.js"));
}

static const char *const modules[][2] = {
    { "/project/value.js", "export const text = 'é☃'; export const object = {}; export let count = 0; export const next = () => ++count; export default 5;" },
    { "/project/throws.js", "throw new RangeError('at the start');" },
    { "/project/plain.js", "throw { a: 1 };" },
    { "/project/broken.js", "export const x = ;" },
};

static JSModuleDef *load(JSContext *context, const char *name, void *opaque)
{
    for (size_t i = 0; i < countof(modules); i++) {
        if (strcmp(name, modules[i][0]))
            continue;
        JSValue compiled = JS_Eval(context, modules[i][1], strlen(modules[i][1]), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(compiled))
            return NULL;
        JSModuleDef *module = JS_VALUE_GET_PTR(compiled);
        JS_FreeValue(context, compiled);
        return module;
    }
    JS_ThrowReferenceError(context, "no module '%s'", name);
    return NULL;
}

static void setup(void)
{
    static bool done;
    if (done)
        return;
    done = true;
    JS_SetModuleLoaderFunc(rt, NULL, load, NULL);
    define_shadow_realm(ctx);
    js("globalThis.realm = new ShadowRealm();"
       "globalThis.thrownBy = f => { try { f() } catch (error) { return error.constructor === globalThis[error.name] ? `${error.name}: ${error.message}` : 'foreign' } return 'nothing' };");
}

static void the_constructor_has_the_shape_of_bun(void)
{
    setup();
    CHECK(holds("ShadowRealm.name === 'ShadowRealm' && ShadowRealm.length === 0"));
    CHECK(holds("Reflect.ownKeys(ShadowRealm.prototype).map(String).join() === 'evaluate,importValue,constructor,Symbol(Symbol.toStringTag)'"));
    CHECK(holds("ShadowRealm.prototype.evaluate.length === 1 && ShadowRealm.prototype.importValue.length === 2"));
    CHECK(holds("String(realm) === '[object ShadowRealm]' && realm.constructor === ShadowRealm && Reflect.ownKeys(realm).length === 0"));
    CHECK(holds("thrownBy(() => ShadowRealm()) === 'TypeError: calling ShadowRealm constructor without new is invalid'"));
    CHECK(holds("thrownBy(() => ShadowRealm.prototype.evaluate.call({}, '1')) === 'TypeError: `%ShadowRealm%.evaluate requires that |this| be a ShadowRealm instance'"));
    CHECK(holds("thrownBy(() => ShadowRealm.prototype.importValue.call(1)) === 'TypeError: `%ShadowRealm%.importValue requires that |this| be a ShadowRealm instance'"));
    CHECK(holds("(() => { class Own extends ShadowRealm {} const own = new Own(); return own instanceof Own && own.evaluate('6 * 7') === 42 })()"));
}

static void evaluate_runs_in_a_realm_of_its_own(void)
{
    setup();
    CHECK(holds("realm.evaluate('1 + 1') === 2 && realm.evaluate(\"'é☃'\") === 'é☃' && realm.evaluate(\"'ab'\") === 'ab' && realm.evaluate('10n ** 30n') === 10n ** 30n"));
    CHECK(holds("realm.evaluate(\"Symbol.for('x')\") === Symbol.for('x') && realm.evaluate('undefined') === undefined && realm.evaluate('null') === null"));
    CHECK(holds("realm.evaluate('globalThis.inner = 1; var own = 5; own') === 5 && realm.evaluate('inner + own') === 6 && !('inner' in globalThis) && !('own' in globalThis)"));
    CHECK(holds("realm.evaluate('const c = 1; let d = 2; 1') === 1 && realm.evaluate('typeof c + typeof d') === 'undefinedundefined'"));
    CHECK(holds("realm.evaluate('\"use strict\"; var strict = 1; strict') === 1 && realm.evaluate('typeof strict') === 'undefined'"));
    CHECK(holds("realm.evaluate('this === globalThis') && realm.evaluate('eval(\"var z = 1\"); typeof z') === 'number'"));
    CHECK(holds("realm.evaluate('new ShadowRealm().evaluate(\"2 + 3\")') === 5"));
    CHECK(holds("thrownBy(() => realm.evaluate(1)) === 'TypeError: `%ShadowRealm%.evaluate requires that the |sourceText| argument be a string'"));
    CHECK(holds("thrownBy(() => realm.evaluate('({})')) === 'TypeError: value passing between realms must be callable or primitive'"));
    CHECK(holds("thrownBy(() => realm.evaluate('[]')).startsWith('TypeError: value passing')"));
}

static void errors_of_evaluate_stay_in_the_realm(void)
{
    setup();
    CHECK(holds("thrownBy(() => realm.evaluate('var a = ;')).startsWith('SyntaxError: ')"));
    CHECK(holds("thrownBy(() => realm.evaluate('return 1')).startsWith('SyntaxError: ')"));
    CHECK(holds("thrownBy(() => realm.evaluate('eval(\"var a = ;\")')).startsWith('TypeError: ')"));
    CHECK(holds("thrownBy(() => realm.evaluate('throw new SyntaxError(\"se\")')) === 'TypeError: se'"));
    js("globalThis.ofEvaluate = source => thrownBy(() => realm.evaluate('throw ' + source))");
    CHECK(holds("ofEvaluate('1') === 'TypeError: 1' && ofEvaluate('null') === 'TypeError: null' && ofEvaluate(\"'é☃'\") === 'TypeError: é☃' && ofEvaluate('5n') === 'TypeError: 5'"));
    CHECK(holds("ofEvaluate('new Error(\"boom\")') === 'TypeError: boom' && ofEvaluate('({ message: \"m\" })') === 'TypeError: m' && ofEvaluate('new Error(\"\")') === 'TypeError: '"));
    CHECK(holds("['new Error()', '({})', '[1]', '(function () {})', '({ __proto__: { message: \"inh\" } })', '({ get message() { throw 1 } })',"
                " 'new Proxy(new Error(\"px\"), {})', '({ message: { toString() { throw {} } } })']"
                ".every(source => ofEvaluate(source) === 'TypeError: Error encountered during evaluation')"));
    CHECK(holds("ofEvaluate('({ message: undefined })') === 'TypeError: undefined'"));
    CHECK(holds("ofEvaluate('Symbol()').startsWith('TypeError: ') && ofEvaluate('({ message: Symbol() })').startsWith('TypeError: ')"));
    CHECK(holds("thrownBy(() => realm.evaluate('missing')) === 'TypeError: missing is not defined'"));
}

static void wrapped_functions_let_only_primitives_and_functions_through(void)
{
    setup();
    js("globalThis.wrapped = realm.evaluate('function foo(a, b) { return a + b } foo');");
    CHECK(holds("typeof wrapped === 'function' && wrapped(2, 3) === 5 && wrapped('é', '☃') === 'é☃'"));
    CHECK(holds("Object.getPrototypeOf(wrapped) === Function.prototype && Reflect.ownKeys(wrapped).join() === 'length,name' && wrapped.name === 'foo' && wrapped.length === 2"));
    CHECK(holds("(d => !d.writable && !d.enumerable && d.configurable)(Object.getOwnPropertyDescriptor(wrapped, 'name'))"));
    CHECK(holds("thrownBy(() => new wrapped()).startsWith('TypeError: ')"));
    CHECK(holds("thrownBy(() => wrapped({}, 1)).startsWith('TypeError: value passing') && thrownBy(() => wrapped.call({}, 1, 2)).startsWith('TypeError: value passing')"));
    CHECK(holds("realm.evaluate('f => f(1)')(x => x + 1) === 2"));
    CHECK(holds("realm.evaluate('f => f(y => y * 2)')(g => g(21)) === 42"));
    CHECK(holds("realm.evaluate('f => Object.getPrototypeOf(f) === Function.prototype && !(\"own\" in f)')(Object.assign(() => 1, { own: 1 }))"));
    CHECK(holds("realm.evaluate('f => `${f.name}${f.length}${Reflect.ownKeys(f)}`')(function abc(a, b, c) {}) === 'abc3length,name'"));
    CHECK(holds("realm.evaluate('function f() { \"use strict\"; return this } f').call(5) === 5"));
    CHECK(holds("realm.evaluate('(function f(a) {}).bind(null)').name === 'bound f'"));
    js("globalThis.lengthOf = source => realm.evaluate(`const f = (a, b, c) => 0; Object.defineProperty(f, 'length', { value: ${source} }); f`).length");
    CHECK(holds("lengthOf('-5') === 0 && lengthOf('2.9') === 2 && lengthOf('Infinity') === Infinity && lengthOf('-Infinity') === 0 && lengthOf('NaN') === 0 && lengthOf('\"3\"') === 0"));
    CHECK(holds("(f => f.length === 0 && f.name === '')(realm.evaluate('const g = () => 0; delete g.length; delete g.name; g'))"));
    CHECK(holds("realm.evaluate('const h = () => 0; Object.defineProperty(h, \"name\", { value: 1 }); h').name === ''"));
    CHECK(holds("thrownBy(() => realm.evaluate('const i = () => 0; Object.defineProperty(i, \"name\", { get() { throw 1 } }); i')) === 'TypeError: wrapping returned function throws an error'"));
    CHECK(holds("thrownBy(() => realm.evaluate('new Proxy(() => 0, { getOwnPropertyDescriptor() { throw 1 } })')) === 'TypeError: wrapping returned function throws an error'"));
    CHECK(holds("(() => { const { proxy, revoke } = Proxy.revocable(() => 1, {}); revoke(); return thrownBy(() => realm.evaluate('f => 1')(proxy)) })() === 'TypeError: wrapping returned function throws an error'"));
    CHECK(holds("(() => { const { proxy, revoke } = Proxy.revocable(() => 1, {}); const f = realm.evaluate('f => () => f()')(proxy); revoke(); return thrownBy(f) })().startsWith('TypeError: ')"));
}

static void errors_of_wrapped_functions_stay_in_the_realm(void)
{
    setup();
    js("globalThis.ofCall = source => thrownBy(realm.evaluate('() => { throw ' + source + ' }'))");
    CHECK(holds("ofCall('new Error(\"o\")') === 'TypeError: o' && ofCall('1') === 'TypeError: 1' && ofCall(\"'é☃'\") === 'TypeError: é☃' && ofCall('new AggregateError([], \"agg\")') === 'TypeError: agg'"));
    CHECK(holds("['({ message: \"m\" })', 'new Error()', 'new Proxy(new Error(\"px\"), {})', '(e => (e.message = {}, e))(new Error(\"x\"))', 'Error.prototype', '({})']"
                ".every(source => ofCall(source) === 'TypeError: Type error')"));
    CHECK(holds("ofCall('Symbol()') === 'TypeError: Type error' && ofCall(\"''\") === 'TypeError: Type error' && ofCall('new Error(\"\")') === 'TypeError: Type error'"));
    CHECK(holds("ofCall('(e => (e.message = 0, e))(new Error())') === 'TypeError: 0'"));
    CHECK(holds("realm.evaluate('f => { try { f() } catch (e) { return `${e instanceof TypeError} ${e.message}` } }')(() => { throw new Error('out') }) === 'true out'"));
    CHECK(holds("realm.evaluate('f => { try { f() } catch (e) { return `${e instanceof TypeError} ${e.message}` } }')(() => ({})) === 'true value passing between realms must be callable or primitive'"));
}

static void deep_wrapping_ends_in_an_error(void)
{
    setup();
    CHECK(holds("(() => { const identity = realm.evaluate('f => f'); let f = x => x; for (let i = 0; i < 4000; i++) f = identity(f); try { f(1) } catch (error) { return error instanceof RangeError || error instanceof TypeError } return false })()"));
    collect();
}

static void import_value_gives_exports(void)
{
    setup();
    js("globalThis.seen = []; globalThis.ask = (specifier, name) => realm.importValue(specifier, name).then(value => seen.push(value), error => seen.push(`${error.constructor === TypeError} ${error.message}`));");
    js("globalThis.promise = realm.importValue('./value.js', 'text'); promise.catch(() => {});");
    CHECK(holds("Object.getPrototypeOf(promise) === Promise.prototype"));
    js("ask('./value.js', 'text'); ask('./value.js', 'default'); ask('./value.js', 'next').then(() => seen.push(seen.at(-1)(), realm.importValue === undefined));");
    jobs();
    CHECK(holds("seen[0] === 'é☃' && seen[1] === 5 && typeof seen[2] === 'function' && seen.includes(1)"));
    js("seen = []; ask('./value.js', 'missing'); ask('./value.js', 'toString'); ask('./value.js', 'object'); ask({ toString: () => './value.js' }, 'default');");
    jobs();
    CHECK(holds("seen.filter(line => line === 'true %ShadowRealm%.importValue requires |exportName| to exist in the |specifier|').length === 2"));
    CHECK(holds("seen.includes('true value passing between realms must be callable or primitive') && seen.includes(5)"));
    js("seen = []; ask('./throws.js', 'x'); ask('./plain.js', 'x'); ask('./broken.js', 'x'); ask('./none.js', 'x');");
    jobs();
    CHECK(holds("seen.length === 4 && seen.includes('true RangeError: at the start') && seen.includes('true [object Object]')"));
    CHECK(holds("seen.some(line => line.startsWith('true SyntaxError: ')) && seen.some(line => line.startsWith('true ReferenceError: no module'))"));
    CHECK(holds("thrownBy(() => realm.importValue('./value.js')) === 'TypeError: `%ShadowRealm%.importValue requires that the |exportName| argument be a string'"));
    CHECK(holds("thrownBy(() => realm.importValue({ toString() { throw new RangeError('z') } }, 'a')) === 'RangeError: z'"));
    js("seen = []; realm.evaluate(\"cb => { import('./value.js').then(m => cb(m.text)) }\")(value => seen.push(value));");
    jobs();
    CHECK(holds("seen.join() === 'é☃'"));
}

static int interrupt(JSContext *engine, void *opaque)
{
    return 1;
}

static void a_termination_goes_through(void)
{
    setup();
    js("globalThis.spin = realm.evaluate('() => { for (;;) {} }');");
    JS_SetInterruptHandler(rt, interrupt, NULL);
    js("try { spin() } catch {}");
    CHECK(JS_HasException(ctx));
    JSValue error = JS_GetException(ctx);
    CHECK(JS_IsUncatchableError(error));
    JS_FreeValue(ctx, error);
    js("try { realm.evaluate('for (;;) {}') } catch {}");
    CHECK(JS_HasException(ctx));
    error = JS_GetException(ctx);
    CHECK(JS_IsUncatchableError(error));
    JS_FreeValue(ctx, error);
    JS_SetInterruptHandler(rt, NULL, NULL);
}

static void realms_go_with_their_objects(void)
{
    setup();
    int before = realms_made;
    js("for (let i = 0; i < 4; i++) new ShadowRealm().evaluate('() => 1');");
    collect();
    CHECK(realms_made == before + 4);
    CHECK(holds("(() => { const kept = new ShadowRealm().evaluate('let n = 0; () => ++n'); return kept() + kept() })() === 3"));
    js("globalThis.kept = new ShadowRealm().evaluate('globalThis.n = 0; () => ++n');");
    collect();
    CHECK(holds("kept() === 1 && kept() === 2"));
    js("delete globalThis.kept; delete globalThis.spin; delete globalThis.wrapped; delete globalThis.realm; delete globalThis.promise; seen = [];");
    collect();
}

static void keyed_promises_collect_the_values(void)
{
    CHECK(lk_language_define_keyed_promises(ctx));
    js("var out = {}; var note = (name, promise) => promise.then(value => { out[name] = value }, error => { out[name] = 'rejected ' + error.message })");
    js("var s = Symbol('s'); var late = Promise.withResolvers()");
    js("note('all', Promise.allKeyed({ late: late.promise, v: 1, then2: { then(r) { r(3) } }, 2: 'i', [s]: Promise.resolve(4) })); late.resolve('last')");
    js("note('settled', Promise.allSettledKeyed({ a: Promise.reject(new Error('no')), b: 2 }))");
    js("note('empty', Promise.allKeyed({})); note('bad', Promise.allKeyed(1)); note('first', Promise.allKeyed({ a: new Promise(() => {}), b: Promise.reject(new Error('r')) }))");
    js("note('hidden', Promise.allKeyed(Object.create({ i: 1 }, { h: { value: 1 }, s: { value: 2, enumerable: true } })))");
    jobs();
    CHECK(holds("Object.getPrototypeOf(out.all) === null && Reflect.ownKeys(out.all).map(String).join() === '2,late,v,then2,Symbol(s)'"));
    CHECK(holds("out.all.late === 'last' && out.all.v === 1 && out.all.then2 === 3 && out.all[2] === 'i' && out.all[s] === 4"));
    CHECK(holds("out.settled.a.status === 'rejected' && out.settled.a.reason.message === 'no' && out.settled.b.status === 'fulfilled' && out.settled.b.value === 2"));
    CHECK(holds("Reflect.ownKeys(out.empty).length === 0 && Object.getPrototypeOf(out.empty) === null"));
    CHECK(holds("out.bad === 'rejected Keyed promise combinators require that the first argument be an object'"));
    CHECK(holds("out.first === 'rejected r' && Object.keys(out.hidden).join() === 's'"));
    CHECK(holds("Promise.allKeyed.name === 'allKeyed' && Promise.allKeyed.length === 1 && !Object.keys(Promise).length"));
    js("class Derived extends Promise {}; var made = Derived.allKeyed({ k: 1 }); note('derived', made)");
    jobs();
    CHECK(holds("made instanceof Derived && out.derived.k === 1"));
    js("var both = settle => { var given = [], seen = []; function Made(run) { run(value => { seen.push(JSON.stringify(value)) }, () => {}) }"
       "    Made.resolve = () => ({ then(...functions) { given.push(functions) } });"
       "    Promise.allSettledKeyed.call(Made, { x: 1, y: 2 }); settle(given); return seen.join() }");
    CHECK(holds("both(([x]) => { x[0](1); x[1](2); x[0](3) }) === ''"));
    CHECK(holds("both(([x, y]) => { x[1](1); x[0](2); y[0](3); y[1](4) }) === '{\"x\":{\"status\":\"rejected\",\"reason\":1},\"y\":{\"status\":\"fulfilled\",\"value\":3}}'"));
    js("try { Promise.allKeyed.call(1, {}) } catch (e) { out.thrown = e.constructor.name }");
    CHECK(holds("out.thrown === 'TypeError'"));
    js("made = late = s = out = note = both = undefined");
}

RUN_TESTS(
    { "the constructor has the shape of bun", the_constructor_has_the_shape_of_bun },
    { "evaluate runs in a realm of its own", evaluate_runs_in_a_realm_of_its_own },
    { "errors of evaluate stay in the realm", errors_of_evaluate_stay_in_the_realm },
    { "wrapped functions let only primitives and functions through", wrapped_functions_let_only_primitives_and_functions_through },
    { "errors of wrapped functions stay in the realm", errors_of_wrapped_functions_stay_in_the_realm },
    { "deep wrapping ends in an error", deep_wrapping_ends_in_an_error },
    { "importValue gives exports", import_value_gives_exports },
    { "a termination goes through", a_termination_goes_through },
    { "realms go with their objects", realms_go_with_their_objects },
    { "keyed promises collect the values", keyed_promises_collect_the_values })

#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void prepare(void)
{
    js("globalThis.run = text => { try { return String((0, eval)(text)) } catch (error) { return `${error.name}: ${error.message}` } };"
       "globalThis.refused = text => { try { new Function(text); return false } catch (error) { if (error.name !== 'SyntaxError') throw error; return true } };"
       "undefined");
}

static void sloppy_code_assigns_to_a_call_at_run_time(void)
{
    js("globalThis.calls = 0; globalThis.f = function () { calls++; return { valueOf() { calls += 100 } } }; f.f = f");
    CHECK(holds("['f() = calls++', 'f() += calls++', 'f() **= 1', '(f()) = 1', 'f.f() = 1', 'f(...[1]) = 1', 'f.f(...[1]) = 1', 'x = f() = 1', 'for (f() = 1;;) break']"
                "  .every(text => run(text) === 'ReferenceError: Left side of assignment is not a reference.')"));
    CHECK(holds("calls === 9"));
    CHECK(holds("run('f()++') === 'ReferenceError: Postfix ++ operator applied to value that is not a reference.'"));
    CHECK(holds("run('f()--') === 'ReferenceError: Postfix -- operator applied to value that is not a reference.'"));
    CHECK(holds("run('++f()') === 'ReferenceError: Prefix ++ operator applied to value that is not a reference.'"));
    CHECK(holds("run('--f()') === 'ReferenceError: Prefix -- operator applied to value that is not a reference.'"));
    CHECK(holds("run('for (f() in { a: 1 });') === 'ReferenceError: Left side of for-in statement is not a reference.'"));
    CHECK(holds("run('for (f() of [1]);') === 'ReferenceError: Left side of for-of statement is not a reference.'"));
    CHECK(holds("calls === 15"));
    CHECK(holds("run('for (f() of []); 5') === '5' && run('if (0) f() = 1; 7') === '7' && run('for (f(); calls < 17;) f(); calls') === '17'"));
    CHECK(holds("run('eval(\"1\") = 2').startsWith('ReferenceError') && run('eval(...[\"1\"]) = 2').startsWith('ReferenceError')"));
    CHECK(holds("run('with ({ k() { return 1 } }) { k() = 1 }').startsWith('ReferenceError')"));
    CHECK(holds("run('try { f() = 1 } catch { 1 } finally { 2 }') === '1'"));
    js("delete globalThis.calls; delete globalThis.f");
}

static void other_code_that_assigns_to_a_call_is_refused(void)
{
    CHECK(holds("['f() &&= 1', 'f() ||= 1', 'f() ?\?= 1', '[f()] = [1]', '({ a: f() } = {})', '[...f()] = []', 'new f() = 1', 'new f(...a) = 1', 'f`` = 1', 'f``++', 'f?.() = 1',"
                " 'f?.()++', 'import(1) = 1', 'typeof f() = 1', 'delete f() = 1', '\"use strict\"; f() = 1', '\"use strict\"; f()++', '\"use strict\"; for (f() of []);']"
                "  .every(refused)"));
    CHECK(holds("['f().a = 1', 'f()[0]++', 'f``.a = 1', 'f``()', 'f()()', 'f()``', 'f(...a)()', 'f``.a()'].every(text => !refused(text))"));
}

static void a_pattern_begins_an_assignment(void)
{
    CHECK(holds("['1 + {} = 0', '-[a] = [1]', 'typeof {} = 0', '!{} = 1', 'new [a] = [1]', '({}) = 1', '1 in {} = 0', 'async () => { await {} = 1 }',"
                " 'class C { #f; constructor() { #f in {} = 0 } }'].every(refused)"));
    CHECK(holds("run('1 ? 2 : [a] = [1]') === '2' && run('[a] = [b] = [7]; a + b') === '14' && run('x = [y] = [6]; x[0] + y') === '12'"));
    CHECK(holds("run('({ a } = { a: 3 }).a') === '3' && run('1, { a } = { a: 4 }; a') === '4' && run('`${[a] = [5]}${a}`') === '55'"));
    CHECK(holds("run('for ([a] = [8];;) break; a') === '8' && run('(b => [a] = [b])(9); a') === '9' && run('f = async b => { ({ a } = b) }; f({ a: 10 }); a') === '10'"));
    CHECK(holds("run('[[a] = [11]] = []; a') === '11' && run('({ a: { b } = { b: 12 } } = {}); b') === '12' && run('Math.max([a] = [13]); a') === '13'"));
    js("['a', 'b', 'x', 'y', 'f'].forEach(name => delete globalThis[name])");
}

static void a_field_named_get_ends_with_its_line(void)
{
    CHECK(holds("run('new class { get\\n*a() {} }').length && run('var o = new class { get\\n*a() {} }; Object.hasOwn(o, \"get\") + typeof o.a') === 'truefunction'"));
    CHECK(holds("run('var c = class { static set\\n*a() {} }; Object.hasOwn(c, \"set\") + typeof c.prototype.a') === 'truefunction'"));
    CHECK(holds("run('new class { get\\na() { return 5 } }().a') === '5'"));
    CHECK(holds("['(class { get *a() {} })', '(class { set *a() {} })', '({ get\\n*a() {} })'].every(refused)"));
    js("delete globalThis.o; delete globalThis.c");
}

static void promise_try_returns_a_promise_of_its_class(void)
{
    js("globalThis.kept = Promise.resolve(1); globalThis.log = [];"
       "globalThis.Sub = class extends Promise { constructor(executor) { log.push('constructor'); super(executor) } }");
    CHECK(holds("Promise.try(() => kept) === kept"));
    CHECK(holds("Sub.try(() => { log.push('callback') }) instanceof Sub && log.join() === 'callback,constructor'"));
    CHECK(holds("Sub.try(() => kept) !== kept"));
    js("Promise.try((...all) => { throw all }, 2, 3).catch(error => { log = error }); Promise.try(3).catch(error => { log.push(error.name) })");
    jobs();
    CHECK(holds("log.join() === '2,3,TypeError'"));
    CHECK(holds("run('Promise.try.call({}, () => {})').startsWith('TypeError') && run('Promise.try.call(1, () => {})').startsWith('TypeError')"));
    js("delete globalThis.kept; delete globalThis.log; delete globalThis.Sub");
}

static void with_of_an_array_that_shrinks_meanwhile(void)
{
    js("globalThis.shrunk = (Type, left, value) => {"
       "  const buffer = new ArrayBuffer(3 * Type.BYTES_PER_ELEMENT, { maxByteLength: 3 * Type.BYTES_PER_ELEMENT });"
       "  try { return new Type(buffer).with(0, { valueOf() { buffer.resize(left * Type.BYTES_PER_ELEMENT); return value } }).join() } catch (error) { return error.name }"
       "}");
    CHECK(holds("shrunk(Float64Array, 1, 9) === '9,NaN,NaN' && shrunk(Float32Array, 2, 9) === '9,0,NaN' && shrunk(Int8Array, 1, 9) === '9,0,0'"));
    CHECK(holds("shrunk(BigInt64Array, 1, 9n) === 'TypeError' && shrunk(BigInt64Array, 3, 9n) === '9,0,0' && shrunk(Int8Array, 0, 9) === 'RangeError'"));
    CHECK(holds("(() => { const array = new Int8Array(3); try { array.with(0, { valueOf() { array.buffer.transfer(); return 1 } }) } catch (error) { return error.name } })() === 'RangeError'"));
    js("delete globalThis.shrunk");
}

static void an_assignment_in_with_asks_for_the_name_again(void)
{
    js("globalThis.traps = text => { const log = []; const target = { p: 0 };"
       "  const scope = new Proxy(target, new Proxy({}, { get: (_, trap) => (...all) => { log.push(`${trap}:${String(all[1])}`); return Reflect[trap](...all) } }));"
       "  new Function('scope', `with (scope) { ${text} }`)(scope); return `${log.join()} ${target.p}` }");
    CHECK(holds("traps('p = 1') === 'has:p,get:Symbol(Symbol.unscopables),has:p,set:p,getOwnPropertyDescriptor:p,defineProperty:p 1'"));
    CHECK(holds("traps('p += 2') === 'has:p,get:Symbol(Symbol.unscopables),get:p,has:p,set:p,getOwnPropertyDescriptor:p,defineProperty:p 2'"));
    CHECK(holds("run('with ({ get a() { return 1 }, b: 1 }) { b = 5; b }') === '5'"));
    js("globalThis.strictly = (scope, value) => { new Function('scope', 'value', `with (scope) { (function () { 'use strict'; p = value(scope) })() }`)(scope, value); return JSON.stringify(scope) }");
    CHECK(holds("strictly({ p: 1 }, () => 2) === '{\"p\":2}' && strictly({ __proto__: { p: 1 } }, () => 2) === '{\"p\":2}'"));
    CHECK(holds("strictly({ __proto__: new Proxy({ p: 1 }, {}) }, () => 2) === '{\"p\":2}'"));
    CHECK(holds("(() => { try { strictly({ p: 1 }, scope => delete scope.p) } catch (error) { return `${error.name}: ${error.message}` } })() === run('(() => { \"use strict\"; p = 1 })()')"));
    CHECK(holds("(() => { let asked = 0, set = 0; const scope = new Proxy({}, { has: (_, name) => name === 'p' && asked++ === 0, set: () => ++set });"
                "  try { strictly(scope, () => 1) } catch (error) { return error.name + asked + set } })() === 'ReferenceError20'"));
    js("delete globalThis.strictly");
    js("delete globalThis.traps");
}

static int body_count;

static JSModuleDef *load(JSContext *context, const char *name, void *opaque)
{
    static const struct { const char *name, *text; } modules[] = {
        { "setup", "export const gate = Promise.withResolvers()" },
        { "waits", "await 1; log.push('waits')" },
        { "parent", "import 'waits'; log.push('parent')" },
        { "grandparent", "import 'parent'; log.push('grandparent')" },
        { "fails", "import { gate } from 'setup'; await gate.promise" },
        { "above", "import 'fails'" },
        { "space1", "export * as space from 'setup'" },
        { "space2", "import * as other from 'setup'; export { other as space }" },
        { "space3", "export * as space from 'waits'" },
        { "same", "export * from 'space1'; export * from 'space2'" },
        { "clash", "export * from 'space1'; export * from 'space3'" },
    };
    for (size_t i = 0; i < countof(modules); i++) {
        if (strcmp(modules[i].name, name))
            continue;
        body_count++;
        JSValue module = JS_Eval(context, modules[i].text, strlen(modules[i].text), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        JSModuleDef *definition = JS_IsException(module) ? NULL : JS_VALUE_GET_PTR(module);
        JS_FreeValue(context, module);
        return definition;
    }
    return NULL;
}

static void run_module(const char *name, const char *text)
{
    js("globalThis.log = []");
    JSValue result = JS_Eval(ctx, text, strlen(text), name, JS_EVAL_TYPE_MODULE);
    CHECK(!JS_IsException(result));
    JS_FreeValue(ctx, result);
    jobs();
}

static void a_module_that_waited_is_done(void)
{
    JS_SetModuleLoaderFunc(rt, NULL, load, NULL);
    run_module("main", "import 'parent'; await import('grandparent'); await import('parent'); log.push('end')");
    CHECK(holds("log.join() === 'waits,parent,grandparent,end'"));
    run_module("order", "import { gate } from 'setup';"
                        "const below = import('fails'); const above = import('above');"
                        "above.catch(() => log.push('above')); below.catch(() => log.push('below'));"
                        "Promise.resolve().then(() => 1).then(() => 1).then(() => gate.reject(new Error('no')))");
    CHECK(holds("log.join() === 'below,above'"));
    CHECK(body_count == 6);
    JS_SetModuleLoaderFunc(rt, NULL, NULL, NULL);
    js("delete globalThis.log");
}

static void one_namespace_has_many_exporters(void)
{
    JS_SetModuleLoaderFunc(rt, NULL, load, NULL);
    run_module("one", "import { space } from 'same'; import * as all from 'same'; log.push(typeof space.gate, Object.keys(all))");
    CHECK(holds("log.join() === 'object,space'"));
    run_module("two", "import * as all from 'clash'; log.push(Object.keys(all).length)");
    CHECK(holds("log.join() === '0'"));
    JS_SetModuleLoaderFunc(rt, NULL, NULL, NULL);
    js("delete globalThis.log");
}

static void clean_up(void)
{
    js("delete globalThis.run; delete globalThis.refused");
}

RUN_TESTS({ "prepare", prepare },
    { "sloppy code assigns to a call at run time", sloppy_code_assigns_to_a_call_at_run_time },
    { "other code that assigns to a call is refused", other_code_that_assigns_to_a_call_is_refused },
    { "a pattern begins an assignment", a_pattern_begins_an_assignment },
    { "a field named get ends with its line", a_field_named_get_ends_with_its_line },
    { "Promise.try returns a promise of its class", promise_try_returns_a_promise_of_its_class },
    { "with() of an array that shrinks meanwhile", with_of_an_array_that_shrinks_meanwhile },
    { "an assignment in with asks for the name again", an_assignment_in_with_asks_for_the_name_again },
    { "a module that waited is done", a_module_that_waited_is_done },
    { "one namespace has many exporters", one_namespace_has_many_exporters },
    { "clean up", clean_up })

#include "harness.h"
#include "../glue/lint_plugins.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void Bun__FetchResponse_finalize(void *context)
{
    (void)context;
}

static uint8_t asked_details[64];
static size_t asked_length;

LintPluginsSpan Bun__Lint__ask(JSContext *context, uint32_t kind, const uint8_t *details, size_t details_length)
{
    (void)context;
    asked_length = details_length < sizeof(asked_details) ? details_length : sizeof(asked_details);
    if (asked_length)
        memcpy(asked_details, details, asked_length);
    static const uint8_t text[] = "gr\xc3\xbc\xc3\x9f" "e, world";
    static const uint32_t words[] = { 1, 2, 3 };
    if (kind == 1)
        return (LintPluginsSpan){ text, sizeof(text) - 1 };
    if (kind == 2)
        return (LintPluginsSpan){ (const uint8_t *)words, sizeof(words) };
    return (LintPluginsSpan){ NULL, 0 };
}

static const LkModuleObserver *observed;

void lk_module_set_observer(JSContext *context, const LkModuleObserver *observer)
{
    (void)context;
    observed = observer;
}

bool lk_module_is_wrapped(JSContext *context)
{
    (void)context;
    return false;
}

static bool extensions_changed;
static bool wants_whole;

bool Bun__hasChangedRequireExtensions(JSContext *context)
{
    (void)context;
    return extensions_changed;
}

bool Bun__Lint__isInKnownPackage(const uint8_t *path, size_t path_length)
{
    static const char known[] = "/known/";
    return path_length >= sizeof(known) - 1 && !memcmp(path, known, sizeof(known) - 1);
}

void Bun__Lint__setWantsWhole(bool value)
{
    wants_whole = value;
}

static const char hooks[] =
    "(function (isLoadingChanged, isCaught, isLoading, isOfKnownPackage, textsOfCallees, makeLazy, isLazy, isPlain, makeAllLazy, setWantsWhole) {\n"
    "  globalThis.natives = { isLoadingChanged, isCaught, isLoading, isOfKnownPackage, textsOfCallees, makeLazy, isLazy, isPlain, makeAllLazy, setWantsWhole };\n"
    "  globalThis.made = 0;\n"
    "  return [(object, key) => { made++; return [key + made, key !== 'again']; }, (object, key, otherwise) => isLazy(object, key) ? otherwise : object[key], () => {}];\n"
    "})";

static void defers_requires(void)
{
    CHECK(Bun__Lint__deferRequires(ctx, (const uint8_t *)hooks, sizeof(hooks) - 1));
    CHECK(observed != NULL);
    CHECK(holds("natives.isLoadingChanged() === false"));
    extensions_changed = true;
    CHECK(holds("natives.isLoadingChanged() === true"));
    extensions_changed = false;
    js("natives.setWantsWhole(true)");
    CHECK(wants_whole);
    js("globalThis.object = { a: 1, b: 2 }; Object.defineProperty(object, 'fixed', { value: 3, enumerable: true })");
    CHECK(holds("natives.makeLazy(object, 'a') && !natives.makeLazy(object, 'fixed') && !natives.makeLazy(object, 'none') && !natives.makeLazy([1], '0')"));
    CHECK(holds("natives.isLazy(object, 'a') && !natives.isLazy(object, 'b') && made === 0"));
    CHECK(holds("Object.keys(object).join() === 'a,b,fixed'"));
    LkValue object = js("object");
    JSAtom a = JS_NewAtom(ctx, "a"), b = JS_NewAtom(ctx, "b");
    JSValue waiting = observed->exported(ctx, lk_decode(object), a);
    CHECK(JS_IsUninitialized(waiting));
    CHECK(observed->is_deferred(ctx, lk_decode(object), a) && !observed->is_deferred(ctx, lk_decode(object), b));
    JS_FreeAtom(ctx, a);
    JS_FreeAtom(ctx, b);
    CHECK(holds("object.a === 'a1' && object.a === 'a1' && !natives.isLazy(object, 'a') && made === 1"));
    CHECK(holds("(d => d.value === 'a1' && d.writable && d.enumerable && d.configurable)(Object.getOwnPropertyDescriptor(object, 'a'))"));
    CHECK(holds("natives.isPlain({}) && !natives.isPlain([]) && !natives.isPlain(null)"));
    CHECK(holds("(natives.makeAllLazy(object), natives.isLazy(object, 'b'))"));
    CHECK(holds("(() => { try { return natives.isCaught(); } catch {} })() === false"));
    observed->imports(ctx, "node:fs");
    CHECK(holds("!natives.isCaught()"));
    observed->imports(ctx, "/a/plugin.js");
    CHECK(holds("natives.isCaught()"));
    js("globalThis.cycle = { again: 1 }; natives.makeLazy(cycle, 'again');");
    CHECK(holds("cycle.again === 'again3' && natives.isLazy(cycle, 'again') && cycle.again === 'again4'"));
    CHECK(holds("Object.keys(cycle).join() === 'again' && (cycle.again = 5, cycle.again === 5) && !natives.isLazy(cycle, 'again')"));
    CHECK(holds("[1, 2, 3].every(i => { const dies_unread = { a: i, b: [i] }; return natives.makeLazy(dies_unread, 'a'); })"));
    collect();
}

static void give_native(void)
{
    give("native", Bun__Lint__nodeFunctions(ctx));
}

static void reads_text(void)
{
    give_native();
    CHECK(holds("native.askText(1) === 'gr\\u00fc\\u00dfe, world'"));
    CHECK(holds("native.askText(1, undefined, 0, 7) === 'gr\\u00fc\\u00dfe'"));
    CHECK(holds("native.askText(1, '', 9) === 'world'"));
    CHECK(holds("native.askText(1, '', 20, 3) === ''"));
    CHECK(holds("native.askText(1, 'why') !== '' "));
    CHECK(asked_length == 3 && !memcmp(asked_details, "why", 3));
    js("native.askText(3)");
    CHECK(threw("TypeError"));
    js("native.askText('1')");
    CHECK(threw("TypeError"));
}

static void reads_words_and_bytes(void)
{
    give_native();
    CHECK(holds("native.askWords(2, '', 2).join() === '1,2'"));
    CHECK(holds("native.askWords(2, '', 100).join() === '1,2,3'"));
    CHECK(holds("native.askWords(2).length === 0"));
    CHECK(holds("native.ask(2) instanceof ArrayBuffer && native.ask(2).byteLength === 12"));
    CHECK(holds("native.ask(3) === null"));
    js("native.ask(2, new Uint32Array([7, 8, 9]).subarray(1))");
    CHECK(asked_length == 8 && asked_details[0] == 8 && asked_details[4] == 9);
    js("native.ask(2, {})");
    CHECK(threw("TypeError"));
}

static void has_lazy_properties(void)
{
    give_native();
    js("globalThis.computed = []; native.setCompute((object, key) => { computed.push(key); if (key === 'bad') throw new RangeError(key); return [key]; })");
    js("globalThis.object = { first: 0 }; native.lazy(object, 'value'); object.last = 1;");
    CHECK(holds("computed.length === 0 && Object.keys(object).join() === 'first,value,last'"));
    CHECK(holds("computed.length === 0"));
    CHECK(holds("object.value === object.value && object.value[0] === 'value' && computed.join() === 'value'"));
    CHECK(holds("(d => !d.get && d.writable && d.enumerable && d.configurable)(Object.getOwnPropertyDescriptor(object, 'value'))"));
    js("globalThis.frozen = {}; native.lazy(frozen, 'kept', true); Object.preventExtensions(frozen);");
    CHECK(holds("Object.isFrozen(frozen) && frozen.kept[0] === 'kept'"));
    CHECK(holds("(d => !d.writable && d.enumerable && !d.configurable)(Object.getOwnPropertyDescriptor(frozen, 'kept'))"));
    js("globalThis.other = {}; native.lazy(other, 'bad');");
    js("other.bad");
    CHECK(threw("RangeError"));
    js("other.bad");
    CHECK(threw("RangeError"));
    CHECK(holds("computed.filter(it => it === 'bad').length === 2"));
    js("globalThis.unread = {}; native.lazy(unread, 'never');");
    js("globalThis.written = {}; native.lazy(written, 'set'); written.set = 3;");
    CHECK(holds("written.set === 3"));
    js("native.lazy(1, 'x')");
    CHECK(threw("TypeError"));
    collect();
}

RUN_TESTS({ "reads text", reads_text },
    { "reads words and bytes", reads_words_and_bytes },
    { "has lazy properties", has_lazy_properties },
    { "defers requires", defers_requires })

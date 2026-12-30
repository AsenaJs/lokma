static char operations[1024];
struct T2Builder;
static void note_operations(const struct T2Builder *t);
#define T2_MAKES(builder) note_operations(builder)
#include "harness.h"

#include <time.h>
#ifdef __linux__
#include <sys/resource.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#endif

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char programs[] = {
#embed "jit/random.js"
    , 0
};

static const char corners[] = {
#embed "jit/corners.js"
    , 0
};

static const char borrowed_values[] = {
#embed "jit/borrow.js"
    , 0
};

static const char literals[] = {
#embed "jit/literals.js"
    , 0
};

static const char properties[] = {
#embed "jit/properties.js"
    , 0
};

static const char unwound[] = {
#embed "jit/unwound.js"
    , 0
};

static const char names[] = {
#embed "jit/names.js"
    , 0
};

static const char conditions[] = {
#embed "jit/conditions.js"
    , 0
};

static const char captured_lists[] = {
#embed "jit/captured.js"
    , 0
};
static const char bits[] = {
#embed "jit/bits.js"
    , 0
};
static const char lent[] = {
#embed "jit/lent.js"
    , 0
};

static const char empty[] = {
#embed "jit/empty.js"
    , 0
};

static const char returns[] = {
#embed "jit/returns.js"
    , 0
};
static const char joins[] = {
#embed "jit/joins.js"
    , 0
};
static const char grown[] = {
#embed "jit/grown.js"
    , 0
};
static const char grown_elements[] = {
#embed "jit/grown-elements.js"
    , 0
};

static const char called_once[] = {
#embed "jit/called-once.js"
    , 0
};

static const char random_called_once[] = {
#embed "jit/called-once-random.js"
    , 0
};

static const char walked[] = {
#embed "jit/walked.js"
    , 0
};

static const char random_walks[] = {
#embed "jit/walks.js"
    , 0
};

static const char loops_and_closures[] = {
#embed "jit/loops.js"
    , 0
};

static const char inside[] = {
#embed "jit/inline.js"
    , 0
};

static const char callbacks[] = {
#embed "jit/callbacks.js"
    , 0
};

static const char random_loops[] = {
#embed "jit/loops-random.js"
    , 0
};

/// A build that is not optimized gets fewer, so that `run.sh --quick` stays quick.
#ifdef __OPTIMIZE__
enum { PROGRAMS = 150, STEPS = 6000 };
#else
enum { PROGRAMS = 25, STEPS = 1500 };
#endif
enum { NEVER = 0 };

/// Translates what is made from now on after so many calls.
static void translate_after(uint32_t calls)
{
    t2_enabled = calls != NEVER;
    t2_calls_before = calls == NEVER ? 1 : calls;
}

static void show_error(JSContext *realm)
{
    JSValue error = JS_GetException(realm);
    const char *text = JS_ToCString(realm, error);
    printf("     threw %s\n", text ? text : "?");
    JS_FreeCString(realm, text);
    JS_FreeValue(realm, error);
}

/// `collectAtNextBirth()`: whatever is born next starts a collection of everything.
static JSValue collects_at_next_birth(JSContext *realm, JSValueConst receiver, int argc, JSValueConst *argv)
{
    JS_SetGCThreshold(rt, 0);
    return JS_UNDEFINED;
}

/// What a script prints, in a realm of its own, or NULL. `first` and `count` are its arguments. A build without optimization needs more of the stack than a runtime allows, only as long as
/// the script runs.
static char *seen_by(uint32_t calls, const char *script, const char *name, int kind, uint32_t first, int count)
{
    char before[256];
    static const char after[] = "lines.join('\\n')", away[] = "globalThis.away = (() => { 'use strict'; return n => parseInt('1' + n); })()";
    char *seen = NULL;
    const size_t stack = rt->stack_size;
    translate_after(calls);
    JS_SetMaxStackSize(rt, 6 << 20);
    JSContext *realm = JS_NewContext(rt);
    snprintf(before, sizeof(before),
             "globalThis.lines = []; globalThis.process = { argv: ['', '', '%u', '%d'], env: {} };"
             "globalThis.console = { log: (...words) => { lines.push(words.join(' ')); } };",
             first, count);
    JS_FreeValue(realm, JS_Eval(realm, before, strlen(before), "before.js", JS_EVAL_TYPE_GLOBAL));
    JS_FreeValue(realm, JS_Eval(realm, away, strlen(away), "elsewhere/away.js", JS_EVAL_TYPE_GLOBAL));
    JSValue global = JS_GetGlobalObject(realm);
    JS_SetPropertyStr(realm, global, "collectAtNextBirth", JS_NewCFunction(realm, collects_at_next_birth, "collectAtNextBirth", 0));
    JS_FreeValue(realm, global);
    JSValue ran = JS_Eval(realm, script, strlen(script), name, kind);
    jobs();
    if (JS_IsException(ran)) {
        show_error(realm);
    } else {
        JSValue lines = JS_Eval(realm, after, strlen(after), "after.js", JS_EVAL_TYPE_GLOBAL);
        const char *text = JS_ToCString(realm, lines);
        seen = text ? strdup(text) : NULL;
        JS_FreeCString(realm, text);
        JS_FreeValue(realm, lines);
    }
    JS_FreeValue(realm, ran);
    JS_FreeContext(realm);
    JS_RunGC(rt);
    JS_SetMaxStackSize(rt, stack);
    return seen;
}

/// The first line that differs. `random.js <number> 1` with SHOW=1 prints the program of that line.
static void say_difference(const char *a, const char *b)
{
    while (*a && *b) {
        size_t m = strcspn(a, "\n"), n = strcspn(b, "\n");
        if (m != n || memcmp(a, b, m)) {
            printf("     interpreter: %.*s, translated: %.*s\n", (int)m, a, (int)n, b);
            return;
        }
        a += m + (a[m] != 0);
        b += n + (b[n] != 0);
    }
}

/// So many of the settings are tried at most.
static size_t most_settings = SIZE_MAX;

static void same_with_each_setting(const char *script, const char *name, uint32_t first, int count)
{
    static const uint32_t settings[] = { 1, 2, 7 };
    char *expected = seen_by(NEVER, script, name, JS_EVAL_TYPE_GLOBAL, first, count);
    CHECK(expected != NULL);
    for (size_t i = 0; expected && i < countof(settings) && i < most_settings; i++) {
        char *seen = seen_by(settings[i], script, name, JS_EVAL_TYPE_GLOBAL, first, count);
        bool is_same = seen && !strcmp(seen, expected);
        CHECK(is_same);
        if (seen && !is_same)
            say_difference(expected, seen);
        free(seen);
    }
    free(expected);
    translate_after(1);
}

static void same_programs(uint32_t first)
{
    same_with_each_setting(programs, "random.js", first, PROGRAMS);
}

static void a_symbol_is_not_its_text(void)
{
    for (uint32_t number = 1; number <= 4; number++)
        same_with_each_setting(names, "names.js", number, STEPS);
}

static void says_with_each_setting(const char *script, const char *name, const char *right)
{
    static const uint32_t settings[] = { NEVER, 1, 2, 7 };
    rt->keeps_shapes = true;
    for (size_t i = 0; i < countof(settings) && i < most_settings; i++) {
        char *seen = seen_by(settings[i], script, name, JS_EVAL_TYPE_MODULE, 0, 0);
        bool is_right = seen && !strcmp(seen, right);
        CHECK(is_right);
        if (seen && !is_right)
            printf("     translated after %u calls:\n%s\n", settings[i], seen);
        free(seen);
    }
    translate_after(1);
}

static void nothing_is_wrong_in_the_corners(void)
{
    says_with_each_setting(corners, "corners.js", "nothing wrong in the corners");
}

static void nothing_is_wrong_with_the_literals(void)
{
    says_with_each_setting(literals, "literals.js", "nothing wrong with the literals");
}

static void nothing_is_wrong_with_the_properties(void)
{
    says_with_each_setting(properties, "properties.js", "nothing wrong with the properties");
}

static void no_condition_goes_wrong(void)
{
    says_with_each_setting(conditions, "conditions.js", "every condition is right");
}

static void what_is_lent_stays(void)
{
    says_with_each_setting(lent, "lent.js", "nobody takes what is lent");
}

static void every_bit_is_right(void)
{
    says_with_each_setting(bits, "bits.js", "every bit is right");
}

static void every_element_is_right(void)
{
    says_with_each_setting(captured_lists, "captured.js", "every element is right");
}

/// A live binding of a module has no value of its own: each read calls a function, whose result nobody else holds.
static void a_live_binding_is_read_each_time(void)
{
    static const uint32_t settings[] = { NEVER, 1 };
    static const struct { const char *use, *expected; int reads; } uses[] = {
        { "() => bound.id", "number", 1 }, { "() => 'id' in bound", "true", 1 }, { "() => { if ('id' in bound) return 1; return 2; }", "1", 1 },
        { "() => bound === bound", "false", 2 }, { "() => typeof bound", "object", 1 }, { "() => (bound ? 1 : 2)", "1", 1 }, { "() => (bound == null ? 1 : 2)", "2", 1 },
        { "() => bound['i' + 'd'] > 0", "true", 1 }, { "() => bound instanceof Object", "true", 1 }, { "() => [bound, bound].length", "2", 2 }, { "() => { const mine = bound; return mine === mine; }", "true", 1 },
        { "() => { let k = 'id'; return bound[k]; }", "number", 1 }, { "() => { let k = 'id'; if (bound[k] === null) return 1; return 2; }", "2", 1 }, { "() => { let k = 0; if (null !== bound[k]) return 1; return bound[k]; }", "1", 1 },
    };
    for (size_t i = 0; i < countof(uses) * countof(settings); i++) {
        const char *use = uses[i / countof(settings)].use, *expected = uses[i / countof(settings)].expected;
        char source[512];
        translate_after(settings[i % countof(settings)]);
        snprintf(source, sizeof(source), "(() => { const use = %s; let bound = 1; return use; })()", use);
        JSValue function = JS_Eval(ctx, source, strlen(source), "live.js", JS_EVAL_TYPE_GLOBAL);
        JSValue reads = JS_Eval(ctx, "globalThis.reads = 0; () => ({ id: ++reads })", 45, "live.js", JS_EVAL_TYPE_GLOBAL);
        JSVarRef *variable = JS_VALUE_GET_OBJ(function)->u.func.var_refs[0];
        CHECK(variable->is_detached && variable->pvalue == &variable->value);
        set_value(ctx, &variable->value, reads);
        variable->pvalue = (JSValue *)&js_live_binding;
        for (int turn = 1; turn <= 5; turn++) {
            JSValue ret = JS_Call(ctx, function, JS_UNDEFINED, 0, NULL);
            const char *text = JS_ToCString(ctx, ret);
            CHECK(text && (!strcmp(expected, "number") ? JS_IsNumber(ret) && atoi(text) == turn : !strcmp(text, expected)));
            JS_FreeCString(ctx, text);
            JS_FreeValue(ctx, ret);
            snprintf(source, sizeof(source), "reads === %d", turn * uses[i / countof(settings)].reads);
            CHECK(holds(source));
        }
        CHECK((JS_VALUE_GET_OBJ(function)->u.func.function_bytecode->t2 != NULL) == (settings[i % countof(settings)] != NEVER));
        JS_FreeValue(ctx, function);
    }
    translate_after(1);
}

static void nothing_is_wrong_in_the_loops(void)
{
    says_with_each_setting(loops_and_closures, "loops.js", "nothing wrong in the loops");
}

/// Whether the function that calls it runs in machine code.
static JSValue calls_from_machine_code(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    return js_bool(ctx->rt->current_stack_frame->prev_frame->t2_code != NULL);
}

/// Called once by the interpreter, with all arguments or with more: the frame of a hot loop moves, so that machine code can go on in it.
static void a_loop_that_is_called_once_leaves_the_interpreter(void)
{
    static const struct { const char *call; bool leaves; } calls[] = {
        { "(function (n, o) { let last; for (let i = 0; i < n; i++) last = ask(); return last && o.a === 1; })(1000, { a: 1 })", true },
        { "(function (n) { let last; for (let i = 0; i < n; i++) last = ask(); return last; })(1000, 2, 3)", true },
        { "(function (n, o) { let last; const f = () => o; for (let i = 0; i < n; i++) last = ask(); o = 7; return last && f() === 7; })(1000, 1)", true },
        { "(function (n) { let last; for (let i = 0; i < n; i++) last = ask(); return last; })(1000)", true },
        { "(function (n) { let last; for (let i = 0; i < n; i++) last = ask(); return last; })(20)", false },
    };
    translate_after(40);
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "ask", JS_NewCFunction(ctx, calls_from_machine_code, "ask", 0));
    for (size_t i = 0; i < countof(calls); i++)
        CHECK(holds(calls[i].call) == calls[i].leaves);
    JS_SetPropertyStr(ctx, global, "ask", JS_UNDEFINED);
    JS_FreeValue(ctx, global);
    says_with_each_setting(called_once, "called-once.js", "every frame moves whole");
    same_with_each_setting(random_called_once, "called-once-random.js", 1, PROGRAMS);
    translate_after(1);
}

/// The number is the digest of what `bun loops-random.js 1 200` of the stock Bun prints, without the newline at its end.
static void closures_see_the_variables_of_bun(void)
{
    static const uint32_t settings[] = { NEVER, 1, 7 };
    for (size_t i = 0; i < countof(settings); i++) {
        char *seen = seen_by(settings[i], random_loops, "loops-random.js", JS_EVAL_TYPE_GLOBAL, 1, 200);
        uint32_t digest = 2166136261u;
        for (const char *p = seen; p && *p; p++)
            digest = (digest ^ (uint8_t)*p) * 16777619u;
        CHECK(digest == 208182744u);
        free(seen);
    }
    translate_after(1);
}

static void variables_hold_what_they_get(void)
{
    says_with_each_setting(empty, "empty.js", "every variable holds its value");
}

static void a_return_leaves_a_try(void)
{
    says_with_each_setting(returns, "returns.js", "every return brings its value");
    says_with_each_setting(joins, "joins.js", "nothing is wrong when texts are joined");
}

/// The table says where a property lies. Here it is made to say something else, and only who asks it sees that. The bit for "absent"
/// is read by the machine code alone, and `patience` counts down there alone.
static void the_machine_code_asks_the_table(void)
{
    js("globalThis.kinds = [{ a: 1, b: 2 }, { c: 0, a: 1, b: 2 }]; globalThis.read = o => o.a; globalThis.pick = (o, k) => o[k]; globalThis.knows = (o, k) => k in o; undefined");
    CHECK(holds("for (let i = 0; i < 8; i++) for (const o of kinds) { read(o); pick(o, 'a'); knows(o, 'a'); } true"));
    JSAtom a = JS_NewAtom(ctx, "a");
    JSShape *shape = JS_VALUE_GET_OBJ(lk_decode(js("kinds[1]")))->shape;
    T2Known *known = t2_known(rt, shape, rt->atom_array[a]);
    for (int i = 0; i < 8 && !t2_is_known(known, shape, rt->atom_array[a]); i++)
        t2_look(rt, shape, rt->atom_array[a]);
    CHECK(t2_is_known(known, shape, rt->atom_array[a]));
    T2Code *code = JS_VALUE_GET_OBJ(lk_decode(js("read")))->u.func.function_bytecode->t2;
    CHECK(code != NULL && code->ic_count == 1);
    if (!code || code->ic_count != 1) {
        JS_FreeAtom(ctx, a);
        return;
    }
    uint8_t before = code->ics[0].patience;
    known->offset += sizeof(JSProperty);
    CHECK(holds("read(kinds[1]) === 2 && read(kinds[0]) === 1 && pick(kinds[1], 'a') === 2"));
    CHECK(code->ics[0].patience == before - 1);
    known->offset -= sizeof(JSProperty);
    known->atom |= T2_ABSENT;
    CHECK(holds("!knows(kinds[1], 'a') && knows(kinds[0], 'a')"));
    known->atom &= ~T2_ABSENT;
    JS_FreeAtom(ctx, a);
    js("delete globalThis.kinds; delete globalThis.read; delete globalThis.pick; delete globalThis.knows");
}

static const T2Code *code_of(const char *function)
{
    return JS_VALUE_GET_OBJ(lk_decode(js(function)))->u.func.function_bytecode->t2;
}

/// What the table says for a write of `m` to an object that has nothing yet and `proto` as its prototype.
static const T2Known *kept_write_of_m(void)
{
    JSAtom m = JS_NewAtom(ctx, "m");
    const T2Known *known = t2_look(rt, JS_VALUE_GET_OBJ(lk_decode(js("Object.create(proto)")))->shape, t2_key(rt->atom_array[m], T2_WRITE));
    JS_FreeAtom(ctx, m);
    return known;
}

/// A new property that hides a plain value of a prototype is remembered as one that no prototype has, and forgotten when anything on the way
/// gets a say in it.
static void a_new_property_may_hide_one_of_the_prototype(void)
{
    static const struct { const char *change, *then; } changes[] = {
        { "Object.defineProperty(proto, 'm', { writable: false })", "refused" },
        { "Object.freeze(proto)", "refused" },
        { "Object.defineProperty(proto, 'm', { get() { return 1 } })", "refused" },
        { "Object.defineProperty(proto, 'm', { set(v) { this.seen = v } })", "seen" },
        { "delete proto.m; Object.defineProperty(below, 'm', { set(v) { this.seen = v } })", "seen" },
        { "delete proto.m; Object.defineProperty(below, 'm', { writable: false })", "refused" },
        { "delete proto.m; Object.setPrototypeOf(proto, { set m(v) { this.seen = v } })", "seen" },
        { "delete proto.m; Object.setPrototypeOf(proto, new Proxy({}, { set(t, k, v, o) { return Reflect.defineProperty(o, 'seen', { value: v, enumerable: true }) } }))", "seen" },
        { "delete proto.m; delete below.m; Object.setPrototypeOf(below, Object.freeze({ m: 0 }))", "refused" },
        { "delete proto.m", "m" },
        { "delete proto.m; delete below.m", "m" },
        { "proto.m = 'other'", "m" },
    };
    rt->keeps_shapes = true;
    js("globalThis.put = (o, k) => { 'use strict'; try { o[k] = 5 } catch { return 'refused' } return Object.keys(o).join() }; globalThis.named = o => { 'use strict'; try { o.m = 5 } catch { return 'refused' } return Object.keys(o).join() }; undefined");
    for (size_t i = 0; i < countof(changes); i++) {
        char text[400];
        rt->t2_hides_lost = 0;
        js("globalThis.below = { m: 1 }; globalThis.proto = Object.create(below); proto.m = 2; undefined");
        CHECK(holds("(() => { for (let i = 0; i < 40; i++) if (put(Object.create(proto), 'm') !== 'm' || named(Object.create(proto)) !== 'm') return false; return true })()"));
        const T2Known *known = kept_write_of_m();
        CHECK(known && known->holder && ((JSShape *)known->holder)->prop_count == 1);
        js(changes[i].change);
        CHECK(strcmp(changes[i].then, "m") == 0 || !kept_write_of_m());
        snprintf(text, sizeof(text), "(() => { for (let i = 0; i < 40; i++) if (put(Object.create(proto), 'm') !== '%s' || named(Object.create(proto)) !== '%s') return false; return true })()", changes[i].then, changes[i].then);
        CHECK(holds(text));
    }
    CHECK(holds("globalThis.proto = Object.create({ get m() {} }), named(Object.create(proto)) === 'refused' && named(Object.create(proto)) === 'refused'") && !kept_write_of_m());
    CHECK(holds("(() => { const whole = v => ({ value: v + 1, writable: true, enumerable: true, configurable: true });"
                "  for (const p of [{ set m(v) { Object.defineProperty(this, 'm', whole(v)) } }, new Proxy({}, { set: (t, k, v, o) => Reflect.defineProperty(o, k, whole(v)) })])"
                "    for (let i = 0; i < 40; i++) { const one = Object.create(p), two = Object.create(p); if (put(one, 'm') !== 'm' || named(two) !== 'm' || one.m !== 6 || two.m !== 6) return false } return true })()"));
    CHECK(holds("globalThis.proto = { m: 1 }, put(Object.preventExtensions(Object.create(proto)), 'm') === 'refused' && put(Object.create(proto), 'm') === 'm' && put(Object.preventExtensions(Object.create(proto)), 'm') === 'refused'"));
    CHECK(holds("(() => { const l = () => { const l = [1, 2]; l[Symbol.iterator] = function* () { yield 7 }; l.map = 3; return l }; for (let i = 0; i < 40; i++) l(); return [...l()].join() === '7' && [...[1, 2]].join() === '1,2' && l().map === 3 })()"));
    js("for (const name of ['put', 'named', 'proto', 'below']) delete globalThis[name]; 0");
}

/// An object that is the only one of its class, and one with very many names, have their layout for themselves and grow in place. Prototypes that change again and
/// again end the remembering, and a full collection forgives some of that.
static void what_hides_a_name_is_not_remembered_at_any_price(void)
{
    rt->keeps_shapes = true;
    rt->t2_hides_lost = 0;
    js("globalThis.hiding = n => { const names = Array.from({ length: n }, (_, i) => 'h' + n + '_' + i); return (0, eval)(`(class { constructor() { ${names.map(m => `this.${m} = 1;`).join(' ')} } ${names.map(m => `${m}() {}`).join(' ')} })`) }; undefined");
    CHECK(JS_REF_COUNT(JS_VALUE_GET_OBJ(lk_decode(js("globalThis.single = new (hiding(30))()")))->shape) == 1);
    js("globalThis.Wide = hiding(90); for (let i = 0; i < 20; i++) globalThis.wide = new Wide(); undefined");
    CHECK(JS_REF_COUNT(JS_VALUE_GET_OBJ(lk_decode(js("wide")))->shape) == 1 && holds("Object.keys(wide).length === 90 && wide.h90_89 === 1 && Object.keys(new Wide()).at(-1) === 'h90_89'"));
    js("globalThis.Few = hiding(3); for (let i = 0; i < 20; i++) globalThis.few = new Few(); globalThis.other = new Few(); undefined");
    CHECK(JS_VALUE_GET_OBJ(lk_decode(js("few")))->shape == JS_VALUE_GET_OBJ(lk_decode(js("other")))->shape && rt->t2_hides);
    js("for (let i = 0; i < 200; i++) { Few.prototype.count = i; new Few(); new Few(); delete Few.prototype.count } undefined");
    CHECK(rt->t2_hides_lost == T2_MOST_HIDES_LOST && !rt->t2_hides);
    JS_RunGC(rt);
    CHECK(rt->t2_hides_lost == T2_MOST_HIDES_LOST - T2_HIDES_FORGIVEN);
    js("for (let i = 0; i < 20; i++) few = new Few(); undefined");
    CHECK(rt->t2_hides && holds("Object.keys(few).join() === 'h3_0,h3_1,h3_2' && few.h3_2 === 1"));
    rt->t2_hides_lost = 0;
    js("for (const name of ['hiding', 'single', 'Wide', 'wide', 'Few', 'few', 'other']) delete globalThis[name]; 0");
}

/// The kind of the property `name` in the object that `source` gives.
static int kind_of(const char *source, const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    JSProperty *pr;
    JSShapeProperty *prs = find_own_property(&pr, JS_VALUE_GET_OBJ(lk_decode(js(source))), atom);
    int kind = !prs ? -1 : (prs->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT && js_autoinit_get_id(pr) == JS_AUTOINIT_ID_BOUND ? JS_PROP_AUTOINIT : prs->flags & JS_PROP_TMASK;
    JS_FreeAtom(ctx, atom);
    return kind;
}

/// `this.m = this.m.bind(this)` leaves a property that waits, in the layout that all such objects have. The first read makes the function, and so does a change of what
/// `bind` has read. Without memory for the function the property goes on waiting. Collections find the method through it.
static void a_bound_function_is_made_when_somebody_asks(void)
{
    rt->bound_walks = 0;
    rt->binds_at_once = false;
    js("globalThis.Bound = class { constructor() { this.m = this.m.bind(this); this.k = this.k.bind(this); this.n = 1; } m(a) { return this.n } k() { return this } }; for (let i = 0; i < 60; i++) new Bound(); globalThis.one = new Bound(); globalThis.two = new Bound(); undefined");
    CHECK(kind_of("one", "m") == JS_PROP_AUTOINIT && kind_of("one", "k") == JS_PROP_AUTOINIT && kind_of("one", "n") == JS_PROP_NORMAL);
    CHECK(holds("(() => { const one = { it() { return this }, last(o) { return this.it.bind(o) } }; for (let i = 0; i < 60; i++) if (one.last(one)() !== one) return false; return true })()"));
    CHECK(JS_VALUE_GET_OBJ(lk_decode(js("one")))->shape == JS_VALUE_GET_OBJ(lk_decode(js("two")))->shape);
    JS_RunGC(rt);
    CHECK(holds("one.m() === 1 && one.m.name === 'bound m' && one.m.length === 1"));
    CHECK(kind_of("one", "m") == JS_PROP_NORMAL && kind_of("one", "k") == JS_PROP_AUTOINIT && kind_of("two", "m") == JS_PROP_AUTOINIT);
    CHECK(holds("two.m() === 1"));
    CHECK(JS_VALUE_GET_OBJ(lk_decode(js("one")))->shape == JS_VALUE_GET_OBJ(lk_decode(js("two")))->shape);
    js("Object.defineProperty(Bound.prototype.k, 'name', { value: 'other' }); undefined");
    CHECK(kind_of("one", "k") == JS_PROP_NORMAL && holds("one.k.name === 'bound k' && one.k() === one && new Bound().k.name === 'bound other'"));
    js("globalThis.three = new Bound(); Object.defineProperty(Bound.prototype.m, 'name', { writable: true }); globalThis.four = new Bound(); undefined");
    CHECK(kind_of("three", "m") == JS_PROP_NORMAL && kind_of("four", "m") == JS_PROP_NORMAL && kind_of("four", "k") == JS_PROP_AUTOINIT);
    js("globalThis.five = new Bound(); undefined");
    JSValueConst five = lk_decode(js("five"));
    JSAtom k = JS_NewAtom(ctx, "k");
    int refused = 0;
    for (int room = 0; room < 4000; room += 16) {
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
        JSValue value = JS_GetProperty(ctx, five, k);
        JS_SetMemoryLimit(rt, 0);
        if (!JS_IsException(value)) {
            CHECK(JS_IsFunction(ctx, value));
            JS_FreeValue(ctx, value);
            break;
        }
        JS_FreeValue(ctx, JS_GetException(ctx));
        refused++;
    }
    JS_FreeAtom(ctx, k);
    CHECK(refused > 0 && kind_of("five", "k") == JS_PROP_NORMAL && holds("five.k() === five"));
    static const struct { const char *change, *now; } changes[] = {
        { "Object.defineProperty(Bound.prototype.k, 'name', { value: 'named' })", "bound named/0" }, { "Object.defineProperty(Bound.prototype.k, 'length', { value: 4 })", "bound k/4" }, { "delete Bound.prototype.k.name", "bound /0" },
        { "delete Bound.prototype.k.length", "bound k/0" }, { "Object.setPrototypeOf(Bound.prototype.k, Object.create(Function.prototype))", "bound k/0" }, { "Object.defineProperty(Bound.prototype.k, 'name', { get() { return 'asked' } })", "bound asked/0" },
    };
    for (size_t i = 0; i < countof(changes); i++) {
        char text[600];
        rt->bound_walks = 0;
        rt->binds_at_once = false;
        js("Bound = class { constructor() { this.m = this.m.bind(this); this.k = this.k.bind(this) } m() {} k() { return this } }; for (let i = 0; i < 60; i++) new Bound(); globalThis.six = new Bound(); undefined");
        CHECK(kind_of("six", "k") == JS_PROP_AUTOINIT && kind_of("six", "m") == JS_PROP_AUTOINIT);
        js(changes[i].change);
        CHECK(kind_of("six", "k") == JS_PROP_NORMAL && kind_of("six", "m") == JS_PROP_AUTOINIT && rt->bound_walks == 1);
        snprintf(text, sizeof(text), "(() => { const now = new Bound().k; return six.k.name === 'bound k' && six.k.length === 0 && six.k() === six && `${now.name}/${now.length}` === '%s' && Object.getPrototypeOf(six.k) === Function.prototype })()", changes[i].now);
        CHECK(holds(text));
    }
    rt->bound_walks = 0;
    js("Bound = class { constructor() { this.a = this.a.bind(this); this.b = this.b.bind(this); this.c = this.c.bind(this); this.d = this.d.bind(this) } a() {} b() {} c() {} d() {} }; for (let i = 0; i < 60; i++) new Bound(); six = new Bound(); undefined");
    for (int i = 0; i < JS_MOST_BOUND_WALKS; i++) {
        char text[100];
        CHECK(kind_of("six", "d") == JS_PROP_AUTOINIT && !rt->binds_at_once);
        snprintf(text, sizeof(text), "Object.defineProperty(Bound.prototype.%c, 'name', { value: 'x' }); undefined", 'a' + i);
        js(text);
    }
    CHECK(rt->binds_at_once && kind_of("six", "d") == JS_PROP_NORMAL && kind_of("new Bound()", "a") == JS_PROP_NORMAL);
    js("Object.defineProperty(Bound.prototype.d, 'name', { value: 'y' }); undefined");
    CHECK(rt->bound_walks == JS_MOST_BOUND_WALKS && holds("six.d.name === 'bound d' && new Bound().d.name === 'bound y'"));
    rt->bound_walks = 0;
    rt->binds_at_once = false;
    js("for (const name of ['Bound', 'one', 'two', 'three', 'four', 'five', 'six']) delete globalThis[name]; 0");
    JS_RunGC(rt);
}

/// A method whose bound functions are wanted does not wait any more, beside one that nobody asks for. One that is asked for now and then goes on waiting. With more properties than
/// a layout that is kept may have, a third is too often already, and a function for a property that is there does not wait.
static void a_method_that_is_asked_for_is_bound_at_once(void)
{
    rt->bound_walks = 0;
    rt->binds_at_once = false;
    js("globalThis.makes = () => class { constructor() { this.m = this.m.bind(this); this.k = this.k.bind(this) } m() { return this } k() {} }; globalThis.asks = o => o.m() === o;"
        "globalThis.Asked = makes(); for (let i = 0; i < 60; i++) if (!asks(new Asked())) throw i; globalThis.one = new Asked(); globalThis.two = new Asked(); undefined");
    CHECK(kind_of("one", "m") == JS_PROP_NORMAL && kind_of("one", "k") == JS_PROP_AUTOINIT && holds("asks(one) && asks(two) && one.m !== two.m"));
    CHECK(JS_VALUE_GET_OBJ(lk_decode(js("one")))->shape == JS_VALUE_GET_OBJ(lk_decode(js("two")))->shape);
    js("globalThis.Seldom = (0, eval)('(class { constructor() { this.m = this.m.bind(this) } m() { return this } })'); for (let i = 0; i < 700; i++) { const o = new Seldom(); if (i % 5 === 0 && !asks(o)) throw i } undefined");
    CHECK(kind_of("new Seldom()", "m") == JS_PROP_AUTOINIT);
    js("globalThis.kept = Array.from({ length: 300 }, () => new Seldom()); for (const o of kept) if (!asks(o)) throw 0; undefined");
    CHECK(kind_of("new Seldom()", "m") == JS_PROP_NORMAL);
    js("globalThis.wide = many => { const names = Array.from({ length: many }, (_, i) => 'm' + i); return (0, eval)(`(class { constructor() { ${names.map(k => `this.${k} = this.${k}.bind(this)`).join(';')} } ${names.map(k => k + '() { return this }').join(' ')} })`) }; undefined");
    js("globalThis.Wide = wide(60); globalThis.Narrow = wide(40); for (const Of of [Wide, Narrow]) for (let i = 0; i < 600; i++) { const o = new Of(); if (i % 3 === 0 && o.m0() !== o) throw i } undefined");
    CHECK(kind_of("new Wide()", "m0") == JS_PROP_NORMAL && kind_of("new Wide()", "m1") == JS_PROP_AUTOINIT);
    CHECK(kind_of("new Narrow()", "m0") == JS_PROP_AUTOINIT && kind_of("new Narrow()", "m1") == JS_PROP_AUTOINIT);
    js("globalThis.Widest = wide(296); for (let i = 0; i < 60; i++) new Widest(); undefined");
    CHECK(kind_of("new Widest()", "m0") == JS_PROP_AUTOINIT && kind_of("new Widest()", "m255") == JS_PROP_AUTOINIT && kind_of("new Widest()", "m256") == JS_PROP_NORMAL);
    CHECK(kind_of("new Widest()", "m295") == JS_PROP_NORMAL && holds("(o => o.m0() === o && o.m255() === o && o.m256() === o && o.m295() === o)(new Widest())"));
    js("globalThis.names = o => { o.constructor = (function Foo() {}).bind(o); o.other = Foo2.bind(o); return o }; globalThis.Foo2 = function () {}; for (let i = 0; i < 60; i++) globalThis.named = names({}); globalThis.words = () => { try { named() } catch (error) { return error.message } }; undefined");
    CHECK(kind_of("named", "constructor") == JS_PROP_NORMAL && kind_of("named", "other") == JS_PROP_AUTOINIT);
    CHECK(holds("(() => { const before = words(); named.constructor; return before === words() && before.includes('bound Foo') })()"));
    js("globalThis.over = many => { const names = Array.from({ length: many }, (_, i) => 'm' + i), p = (0, eval)(`(class { ${names.map(k => k + '() { return this }').join(' ')} })`).prototype; return new Function('p', `return class { ${names.map(k => k + ' = null').join('; ')}; constructor() { ${names.map(k => `this.${k} = p.${k}.bind(this)`).join(';')} } }`)(p) }; undefined");
    js("globalThis.WideOver = over(60); globalThis.NarrowOver = over(40); for (const Of of [WideOver, NarrowOver]) for (let i = 0; i < 200; i++) new Of(); undefined");
    CHECK(kind_of("new WideOver()", "m0") == JS_PROP_NORMAL && holds("(o => o.m59() === o && o.m0 !== new WideOver().m0)(new WideOver())"));
    CHECK(kind_of("new NarrowOver()", "m0") == JS_PROP_AUTOINIT && holds("(o => o.m39() === o)(new NarrowOver())"));
    rt->t2_hides = false;
    js("globalThis.long = 'n'.repeat(200); globalThis.puts = (o, k) => { o[k] = 1 }; globalThis.above = { [long]: 0 }; for (let i = 0; i < 60; i++) puts(Object.create(above), long); undefined");
    CHECK(!rt->t2_hides);
    js("for (const name of ['makes', 'asks', 'Asked', 'Seldom', 'kept', 'one', 'two', 'long', 'puts', 'above', 'wide', 'Wide', 'Narrow', 'over', 'WideOver', 'NarrowOver', 'Widest', 'names', 'Foo2', 'named', 'words']) delete globalThis[name]; 0");
}

/// A collection empties the table. When there is one behind each object, no step is known when it comes again, so each object copies its layout for each field that
/// is bound over, and a method that meets this at most of its objects does not wait any more. One that many classes share, and that each of them makes known once,
/// goes on waiting.
static void a_method_whose_steps_are_never_known_is_bound_at_once(void)
{
    rt->bound_walks = 0;
    rt->binds_at_once = false;
    js("globalThis.over = (many, of) => { const names = Array.from({ length: many }, (_, i) => 'm' + i), p = of ?? (0, eval)(`(class { ${names.map(k => k + '() { return this }').join(' ')} })`).prototype; return new Function('p', `return class { ${names.map(k => k + ' = null').join('; ')}; constructor() { ${names.map(k => `this.${k} = p.${k}.bind(this)`).join(';')} } }`)(p) }; undefined");
    js("globalThis.Often = over(10); globalThis.Seldom = over(10); undefined");
    for (int i = 0; i < 90; i++) {
        js("new Often(); undefined");
        JS_RunGC(rt);
    }
    js("for (let i = 0; i < 90; i++) new Seldom(); undefined");
    CHECK(kind_of("new Often()", "m0") == JS_PROP_NORMAL && kind_of("new Often()", "m9") == JS_PROP_NORMAL && holds("(o => o.m7() === o)(new Often())"));
    CHECK(kind_of("new Seldom()", "m0") == JS_PROP_AUTOINIT && kind_of("new Seldom()", "m9") == JS_PROP_AUTOINIT);
    CHECK(sizeof(JSFunctionBytecode) == 176);
    js("globalThis.shared = (0, eval)('(class { m0() { return this } m1() { return this } })').prototype; globalThis.many = Array.from({ length: 40 }, () => over(2, shared)); for (const Of of many) for (let i = 0; i < 40; i++) new Of(); undefined");
    CHECK(kind_of("new many[0]()", "m0") == JS_PROP_AUTOINIT && kind_of("new many[39]()", "m1") == JS_PROP_AUTOINIT && holds("(o => o.m1() === o)(new many[7]())"));
    js("for (const name of ['over', 'many', 'shared', 'Often', 'Seldom']) delete globalThis[name]; 0");
    JS_RunGC(rt);
}

/// The values of simple fields wait on the stack, and the place of the literal keeps the shape that their names lead to.
static void a_literal_is_born_with_its_values(void)
{
    js("globalThis.point = (x, y, z) => ({ x, y, z }); globalThis.wide = v => ({ a: v, b: v, c: v, d: v, e: v, f: v, g: v, h: v, i: v }); undefined");
    CHECK(holds("point(1, 2, 3).z === 3 && wide(4).i === 4"));
    const T2Code *code = code_of("point");
    CHECK(code != NULL && code->ic_count == 1 && code->ics[0].way.shape && code->ics[0].way.shape->prop_count == 3);
    CHECK(holds("JSON.stringify(point(7, 8, 9)) === '{\"x\":7,\"y\":8,\"z\":9}' && JSON.stringify(wide(1)) === '{\"a\":1,\"b\":1,\"c\":1,\"d\":1,\"e\":1,\"f\":1,\"g\":1,\"h\":1,\"i\":1}'"));
    code = code_of("point");
    const JSObject *point = JS_VALUE_GET_OBJ(lk_decode(js("globalThis.made = point(1, 2, 3)")));
    CHECK(point->shape == code->ics[0].way.shape && js_props_are_inside(point));
    CHECK(JS_VALUE_GET_OBJ(lk_decode(js("({ x: 1, y: 2, z: 3 })")))->shape == point->shape);
    CHECK(!js_props_are_inside(JS_VALUE_GET_OBJ(lk_decode(js("wide(1)")))));
    js("delete globalThis.point; delete globalThis.wide; delete globalThis.made");
}

/// A literal that begins with something else than a simple field, here with a name that could be the start of a getter, is made first. The first
/// object of it tells its place the shape, the second one is born with it: its definitions find the name and only store.
static void a_literal_is_born_with_its_shape(void)
{
    js("globalThis.point = (x, y, z) => ({ get: x, y, z }); undefined");
    CHECK(holds("point(1, 2, 3).z === 3"));
    const T2Code *code = code_of("point");
    CHECK(code != NULL && code->ic_count == 4);
    if (!code || code->ic_count != 4)
        return;
    const JSShape *ends = code->ics[0].way.shape;
    CHECK(ends != NULL && ends->prop_count == 3 && code->ics[1].way.next_shape != NULL);
    CHECK(holds("point(4, 5, 6).y === 5"));
    for (int i = 1; i < 4; i++)
        CHECK(code->ics[i].way.shape == ends && !code->ics[i].way.next_shape && code->ics[i].way.offset == (i - 1) * sizeof(JSProperty));
    CHECK(holds("JSON.stringify(point(7, 8, 9)) === '{\"get\":7,\"y\":8,\"z\":9}'"));
    CHECK(JS_VALUE_GET_OBJ(lk_decode(js("point(1, 2, 3)")))->shape == ends);
    js("delete globalThis.point");
}

/// Every place of the table is taken. A copy still gets in after a few times, wherever the count of the misses stands.
static void a_full_table_learns_a_copy(void)
{
    js("globalThis.config = a => ({ casing: a, escape: a }); globalThis.kept = [config(1), config(2), {}]; undefined");
    CHECK(holds("for (let i = 0; i < 16; i++) config(i); true"));
    JSShape *from = JS_VALUE_GET_OBJ(lk_decode(js("kept[0]")))->shape, *empty = JS_VALUE_GET_OBJ(lk_decode(js("kept[2]")))->shape;
    CHECK(rt->t2_lookups != NULL);
    for (int turn = 0; rt->t2_lookups && turn < 8; turn++) {
        bool assigns = turn >= 4;
        t2_forget(rt, false);
        for (uint32_t i = 0; i < t2_places(rt); i++) {
            if (!rt->t2_lookups[i].shape) {
                JS_REF_COUNT_INC(from);
                rt->t2_lookups[i] = (T2Known){ .shape = from, .key = from };
            }
        }
        rt->t2_misses = turn % 4;
        CHECK(!t2_copies_whole(rt, from, empty, assigns));
        CHECK(holds(assigns ? "for (let i = 0; i < 16; i++) Object.assign({}, kept[i & 1]); true" : "for (let i = 0; i < 16; i++) ({ ...kept[i & 1] }); true"));
        CHECK(t2_copies_whole(rt, from, empty, assigns));
    }
    t2_forget(rt, false);
    js("delete globalThis.config; delete globalThis.kept");
}

static uint32_t taken_places(bool that_depend)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < t2_places(rt); i++)
        count += rt->t2_lookups[i].shape && (!that_depend || rt->t2_lookups[i].holder);
    return count;
}

/// Without memory the table stays as it is. With it, it has twice the places, and each entry is found again with the same answer. When a prototype changes exactly those
/// that hang on one go.
static void a_table_that_grows_loses_nothing(void)
{
    js("globalThis.Kind = class { m() { return 1 } }; globalThis.many = []; for (let i = 0; i < 700; i++) { const o = i & 1 ? new Kind : {}; o['f' + i] = i; o.a = i; many.push(o) } globalThis.read = o => o.a; globalThis.ask = o => o.m; undefined");
    t2_forget(rt, false);
    CHECK(holds("(() => { let sum = 0; for (let i = 0; i < 3; i++) for (const o of many) { sum += read(o); ask(o) } return sum === 3 * 699 * 350 })()"));
    const uint32_t places = t2_places(rt), taken = taken_places(false), dependent = taken_places(true);
    CHECK(taken > 200 && dependent > 50 && dependent < taken && places < T2_MOST_LOOKUPS);
    T2Known *old = rt->t2_lookups, *copy = malloc(places * sizeof(T2Known));
    memcpy(copy, old, places * sizeof(T2Known));

    rt->t2_crowded = places;
    JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + 1024);
    CHECK(!t2_grow_table(rt) && rt->t2_lookups == old && t2_places(rt) == places && taken_places(false) == taken);
    JS_SetMemoryLimit(rt, 0);
    CHECK(!t2_grow_table(rt));
    rt->t2_crowded = places;
    CHECK(t2_grow_table(rt) && t2_places(rt) == 2 * places && taken_places(false) == taken && taken_places(true) == dependent);
    for (uint32_t i = 0; i < places; i++) {
        const T2Known *known = copy[i].shape ? t2_look(rt, copy[i].shape, copy[i].key) : NULL;
        CHECK(!copy[i].shape || (known && known->holder == copy[i].holder && known->offset == copy[i].offset && known->atom == copy[i].atom));
    }
    free(copy);
    t2_forget(rt, true);
    CHECK(taken_places(true) == 0 && taken_places(false) == taken - dependent);
    CHECK(holds("(() => { Kind.prototype.m = 7; for (let i = 0; i < 3; i++) for (const o of many) if (ask(o) !== (o instanceof Kind ? 7 : undefined) || read(o) !== many.indexOf(o)) return false; return true })()"));
    js("for (const name of ['Kind', 'many', 'read', 'ask']) delete globalThis[name]; 0");
}

/// A program that knows more than the first table holds makes it grow by itself, also while its own machine code runs. One that knows little never does, nor one that makes ever new layouts
/// and never comes back for them. What it
/// has grown goes back when nothing was learned between two full collections.
static void a_table_grows_only_for_who_needs_it(void)
{
    js("globalThis.few = [{ a: 1 }, { b: 0, a: 1 }, { c: 0, a: 1 }]; globalThis.read = o => o.a; undefined");
    t2_forget(rt, false);
    const uint32_t places = t2_places(rt);
    CHECK(holds("(() => { let sum = 0; for (let i = 0; i < 20000; i++) sum += read(few[i % 3]); return sum === 20000 })()"));
    CHECK(t2_places(rt) == places);
    js("for (let i = 0; i < 30000; i++) { const o = {}; o['new' + i] = i; o.b = o.c = o.a = 1; if (read(o) + read(o) + read(o) !== 3) throw 0; } undefined");
    CHECK(t2_places(rt) == places);
    if (places < T2_MOST_LOOKUPS)
        CHECK(holds("(() => { const many = []; for (let i = 0; i < 6000; i++) { const o = {}; o['g' + i] = i; o.a = 1; many.push(o) } let sum = 0; for (let i = 0; i < 12; i++) for (const o of many) sum += read(o); return sum === 72000 })()") && t2_places(rt) > places);
    t2_forget(rt, false);
    const uint32_t grown = t2_places(rt);
    CHECK(holds("read(few[0]) + read(few[1]) + read(few[2]) + read({ z: 1, a: 1 }) === 4"));
    if (taken_places(false)) {
        t2_forget(rt, false);
        CHECK(t2_places(rt) == grown);
    }
    t2_forget(rt, false);
    CHECK(t2_places(rt) == T2_LOOKUPS);
    CHECK(holds("read(few[0]) + read(few[1]) + read(few[2]) === 3"));
    js("delete globalThis.few; delete globalThis.read; 0");
}

static const JSShape *next_shape_of(const JSObject *proto)
{
    return find_hashed_shape_proto(rt, (JSObject *)proto, false);
}

static JSObject *object_of(const char *source)
{
    return JS_VALUE_GET_OBJ(lk_decode(js(source)));
}

/// Three of four of the last 64 decide with how much room the next ones are born, and after 4,096 births it has to be earned anew.
static void a_class_earns_its_room(void)
{
    rt->keeps_shapes = true;
    js("globalThis.Five = class { constructor(n = 5) { for (let i = 0; i < n; i++) this['f' + i] = i; } }; globalThis.make = (count, size) => { for (let i = 0; i < count; i++) globalThis.last = new Five(size(i)); }; undefined");
    const JSObject *proto = object_of("Five.prototype");
    js("make(8, i => 16); make(120, i => 2)");
    CHECK(next_shape_of(proto)->room == 0);
    js("make(1000, i => i % 10 ? 2 : 16)");
    CHECK(next_shape_of(proto)->room == 0);
    js("make(130, i => i % 5 ? 5 : 2)");
    CHECK(next_shape_of(proto)->room == 6 && next_shape_of(proto)->prop_size == 6);
    js("globalThis.wide = new Five(2); undefined");
    CHECK(object_of("wide")->shape->prop_size == 6);
    CHECK(holds("JSON.stringify(new Five()) === JSON.stringify({ f0: 0, f1: 1, f2: 2, f3: 3, f4: 4 })"));
    js("make(4096, i => 2)");
    CHECK(next_shape_of(proto)->room == 0 && object_of("last")->shape->prop_size == JS_PROP_INITIAL_SIZE && object_of("wide")->shape->prop_size == 6);
    js("make(130, i => 5); make(130, i => 11)");
    CHECK(next_shape_of(proto)->room == 13 && object_of("last")->shape->prop_size == 13);
    js("const from = []; for (let i = 0; i < 200; i++) from.push({ a: i, b: 1, c: 2, d: 3, e: 4 }); undefined");
    CHECK(next_shape_of(JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT]))->room == 0);
    JSContext *other = JS_NewContext(rt);
    static const char grown[] = "const list = []; for (let i = 0; i < 200; i++) { const o = {}; o.a = 1; o.b = 2; o.c = 3; o.d = 4; list.push(o); } list";
    JSValue list = JS_Eval(other, grown, sizeof(grown) - 1, "other.js", JS_EVAL_TYPE_GLOBAL);
    int64_t length = 0;
    CHECK(!JS_IsException(list) && !JS_GetLength(other, list, &length) && length == 200);
    JS_FreeValue(other, JS_GetException(other));
    JS_FreeValue(other, list);
    CHECK(find_hashed_shape_proto(rt, JS_VALUE_GET_OBJ(other->class_proto[JS_CLASS_OBJECT]), false)->room == 0);
    JS_FreeContext(other);
    js("delete globalThis.Five; delete globalThis.make; delete globalThis.last; delete globalThis.wide");
}

static void the_programs_of_every_run(void)
{
    same_programs(0);
}

static void programs_that_no_run_had_before(void)
{
    uint32_t first = (uint32_t)time(NULL) % 1000000000;
    int before = failures;
    same_programs(first);
    if (failures != before)
        printf("     programs from %u on\n", first);
}

#ifdef __linux__
static bool maps_have(const char *rights)
{
    FILE *maps = fopen("/proc/self/maps", "r");
    char line[512];
    bool found = false;
    while (maps && fgets(line, sizeof(line), maps))
        found |= strstr(line, rights) != NULL;
    if (maps)
        fclose(maps);
    return found;
}
#endif

static const char *const hot = "globalThis.add = (a, b) => a + b; let sum = 0; for (let i = 0; i < 2000; i++) sum = add(sum, i); sum === 1999000";

static void functions_and_loops_are_translated(void)
{
    CHECK(holds(hot));
    JSFunctionBytecode *add = JS_VALUE_GET_OBJ(lk_decode(js("add")))->u.func.function_bytecode;
    CHECK(add->t2 != NULL && t2_is_on(rt));
#ifdef __linux__
    CHECK(!maps_have("rwx"));
#endif
}

static void code_goes_with_the_last_function(void)
{
    for (int i = 0; i < 40; i++) {
        size_t before = JS_GetJITReservedBytes();
        JSRuntime *other = JS_NewRuntime();
        JSContext *realm = JS_NewContext(other);
        JSValue is_right = JS_Eval(realm, "let f = n => n + 1; f(1) + f(2) === 5", strlen("let f = n => n + 1; f(1) + f(2) === 5"), "other.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_VALUE_GET_TAG(is_right) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(is_right));
        CHECK(other->t2_region != NULL && JS_GetJITReservedBytes() > before);
        JS_FreeContext(realm);
        JS_FreeRuntime(other);
        CHECK(JS_GetJITReservedBytes() == before);
    }
}

/// Runtimes one after the other fill the addresses that calls reach. The code of later ones is somewhere else and does the same. What is
/// free far away differs from system to system, so there are three addresses to try.
static void code_out_of_reach_calls_the_same_functions(void)
{
    static const int bits_far_away[] = { 42, 46, 45 };
    bool is_there = false;
    if (T2_REACH >> 30)
        CHECK(!rt->t2_region || !rt->t2_region->has_ways);
    JSRuntime *other = JS_NewRuntime(), *before = rt;
    size_t reserved = JS_GetJITReservedBytes();
    T2Region *far = other->t2_region = js_mallocz_rt(other, sizeof(T2Region));
    for (size_t i = 0; i < countof(bits_far_away) && !far->has_ways; i++) {
        if (is_there)
            t2_give_memory(far);
        is_there = t2_reserve_near(far, (uintptr_t)1 << bits_far_away[i], SIZE_MAX);
    }
    CHECK(is_there);
    CHECK(far->has_ways && !t2_reaches_all(&far->memory));
    JS_SetMaxStackSize(other, 6 << 20);
    rt = other;
    translate_after(1);
    JSContext *realm = JS_NewContext(other);
    static const char keeps[] = "globalThis.kept = n => n + 1; kept(1) + kept(2)";
    JSValue sum = JS_Eval(realm, keeps, strlen(keeps), "kept.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_VALUE_GET_TAG(sum) == JS_TAG_INT && JS_VALUE_GET_INT(sum) == 5);
    char *seen = seen_by(1, corners, "corners.js", JS_EVAL_TYPE_MODULE, 0, 0);
    CHECK(seen && !strcmp(seen, "nothing wrong in the corners"));
    CHECK(other->t2_region && other->t2_region->has_ways && other->t2_region->live > 0);
    free(seen);
    rt = before;
    JS_FreeContext(realm);
    JS_FreeRuntime(other);
    CHECK(JS_GetJITReservedBytes() == reserved);
}

/// A system or a processor more is a file more, and a line in t2_target.h.
static void only_the_files_of_a_system_know_it(void)
{
    static const char *const files[] = { "t2.h", "t2_build.h", "t2_end.h", "t2_far.h", "t2_inline.h", "t2_kinds.h", "t2_layout.h", "t2_loops.h", "t2_native.h", "t2_ops.h", "t2_run.h" };
    static const char *const names[] = { "__linux__", "__APPLE__", "_WIN32", "__x86_64__", "_M_X64", "__aarch64__", "_M_ARM64", "sys/mman.h", "windows.h" };
    for (size_t i = 0; i < countof(files); i++) {
        char path[1024], line[4096];
        snprintf(path, sizeof(path), "%.*s/../jit/%s", (int)(strrchr(__FILE__, '/') - __FILE__), __FILE__, files[i]);
        FILE *file = fopen(path, "r");
        CHECK(file != NULL);
        while (file && fgets(line, sizeof(line), file))
            for (size_t n = 0; n < countof(names); n++)
                if (strstr(line, names[n])) {
                    CHECK(false);
                    printf("     %s has %s\n", files[i], names[n]);
                }
        if (file)
            fclose(file);
    }
}

/// One region of a process is large, the next ones are not, and when it has gone somebody else may have it. Where addresses are limited, or
/// every function is out of reach, the usual size does.
static void one_region_is_large(void)
{
#ifdef T2_LARGE_CODE_SIZE
    enum { ROOM = 60 << 20 };
    bool was_taken = t2_large_is_taken;
    T2Region first = { 0 }, second = { 0 }, third = { 0 };
    t2_large_is_taken = false;
    CHECK(t2_reserve_near(&first, (uintptr_t)t2_reserve, SIZE_MAX) && first.is_large && first.memory.code_size == T2_LARGE_CODE_SIZE);
    CHECK(t2_reserve_near(&second, (uintptr_t)t2_reserve, SIZE_MAX) && !second.is_large && second.memory.code_size == T2_CODE_SIZE);
    CHECK(!first.has_ways && !second.has_ways);
    CHECK(t2_memory_put(&first.memory, first.memory.code + first.memory.code_size - 1, (const uint8_t[]){ 0 }, 1));
    memset(first.memory.data + first.memory.data_size - 1, 0, 1);
    t2_give_memory(&second);
    CHECK(t2_large_is_taken);
    t2_give_memory(&first);
    CHECK(!t2_large_is_taken && !first.memory.code);
    CHECK(t2_reserve_near(&third, (uintptr_t)t2_reserve, SIZE_MAX) && third.is_large);
    t2_give_memory(&third);
    CHECK(t2_reserve_near(&third, (uintptr_t)1 << 42, SIZE_MAX) && !third.is_large && third.has_ways && !t2_large_is_taken);
    t2_give_memory(&third);
    fflush(stdout);
    pid_t child = fork();
    if (child == 0) {
        unsigned long pages = 0;
        FILE *file = fopen("/proc/self/statm", "r");
        bool is_known = file && fscanf(file, "%lu", &pages) == 1;
        rlim_t most = pages * sysconf(_SC_PAGESIZE) + ROOM;
        if (!is_known || setrlimit(RLIMIT_AS, &(struct rlimit){ most, most }))
            _exit(2);
        _exit(t2_reserve_near(&third, (uintptr_t)t2_reserve, SIZE_MAX) && !third.is_large && third.memory.code_size == T2_CODE_SIZE && !t2_large_is_taken ? 0 : 1);
    }
    int status = 0;
    CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    t2_large_is_taken = was_taken;
#endif
}

/// While modules are linked the async function of one is called like any other. Its frame belongs to no JSAsyncFunctionState, and a watched run must not write into one.
static void a_module_is_linked_in_a_watched_run(void)
{
    const uint32_t runs = t2_runs_before, watched = t2_runs_watched;
    translate_after(1);
    t2_runs_before = 1;
    t2_runs_watched = 1;
    for (int i = 0; i < 4; i++) {
        static const char text[] = "export let v = 1; export function f() { return v; } export default class { x = f(); } let s = 0; for (let i = 0; i < 9; i++) s += f() + new (class { y = f(); })().y; globalThis.linked = s; await null; s++;";
        JSValue module = JS_Eval(ctx, text, sizeof(text) - 1, "linked", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        CHECK(!JS_IsException(module));
        JSValue done = JS_EvalFunction(ctx, module);
        for (JSContext *any; JS_ExecutePendingJob(rt, &any) > 0;) { }
        CHECK(!JS_HasException(ctx) && JS_PromiseState(ctx, done) == JS_PROMISE_FULFILLED);
        JS_FreeValue(ctx, done);
        CHECK(holds("linked === 18 && delete globalThis.linked"));
    }
    t2_runs_before = runs;
    t2_runs_watched = watched;
}

static bool is_translated(JSValueConst function) { return JS_VALUE_GET_OBJ(function)->u.func.function_bytecode->t2 != NULL; }

/// A joined text that finds no room: an error as always, whatever the places hold is let go of once, and every text has as many holders as before.
static void a_join_finds_no_memory(void)
{
    enum { MOST = 512, STEP = 8 };
    static const char *const sources[] = {
        "(o => { const a = o.a, b = o.b; return a + b; })", "(o => o.a + o.b)", "(o => (o.a + o.b) + (o.b + o.a))", "(o => { let s = o.a; s += o.b; s += o.a; return s; })",
        "(o => (o.none + o.a) + (o.b + o.none))", "(o => { const f = () => o.none; return (f() + f()) + o.a + (f() + o.b); })", "(o => { try { return o.a + o.b; } catch { return o.b + o.none; } })",
    };
    translate_after(1);
    JSValue o = lk_decode(js("({ a: 'a'.repeat(40), b: 'b'.repeat(30), none: 'x'.replace('x', '') })"));
    JSValue texts[] = { JS_GetPropertyStr(ctx, o, "a"), JS_GetPropertyStr(ctx, o, "b"), JS_GetPropertyStr(ctx, o, "none") };
    int refused = 0, before[countof(texts)];
    for (size_t i = 0; i < countof(texts); i++)
        before[i] = JS_REF_COUNT(JS_VALUE_GET_STRING(texts[i]));
    for (size_t i = 0; i < countof(sources); i++) {
        JSValue function = JS_Eval(ctx, sources[i], strlen(sources[i]), "join.js", JS_EVAL_TYPE_GLOBAL), first = JS_Call(ctx, function, JS_UNDEFINED, 1, vc(&o));
        CHECK(is_translated(function) && JS_IsString(first));
        for (size_t room = 0; room <= MOST; room += STEP) {
            JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
            JSValue ret = JS_Call(ctx, function, JS_UNDEFINED, 1, vc(&o));
            JS_SetMemoryLimit(rt, 0);
            if (JS_IsException(ret)) {
                refused++;
                JS_FreeValue(ctx, JS_GetException(ctx));
            } else {
                CHECK(JS_IsString(ret));
                if (i + 1 < countof(sources))
                    CHECK(js_strict_eq(ctx, ret, first));
            }
            JS_FreeValue(ctx, ret);
            ret = JS_Call(ctx, function, JS_UNDEFINED, 1, vc(&o));
            CHECK(js_strict_eq(ctx, ret, first));
            JS_FreeValue(ctx, ret);
        }
        JS_FreeValue(ctx, first);
        JS_FreeValue(ctx, function);
        for (size_t k = 0; k < countof(texts); k++)
            CHECK(JS_REF_COUNT(JS_VALUE_GET_STRING(texts[k])) == before[k]);
    }
    CHECK(refused > 0);
    for (size_t i = 0; i < countof(texts); i++)
        JS_FreeValue(ctx, texts[i]);
}

/// One function that is too large for what is left of the region stays with the interpreter. The next ones are translated, and what it had taken
/// for its caches is free again. A region without any function goes back at once. The log says so, but only once.
static void no_room_for_one_is_no_reason_for_all(void)
{
    enum { LEFT = 100000 };
    static const char large[] = "new Function('o', 'let t = 0;' + 't += o.a + t % 2;'.repeat(2000) + 'return t')", small[] = "(o => o.a + 1)", without_caches[] = "((a, b) => a + b)";
    bool was_taken = t2_large_is_taken;
    size_t reserved = JS_GetJITReservedBytes();
    t2_large_is_taken = false;
    translate_after(1);
    JSRuntime *other = JS_NewRuntime();
    JSContext *realm = JS_NewContext(other);
    JSValue o = JS_Eval(realm, "({ a: 1 })", 10, "o.js", JS_EVAL_TYPE_GLOBAL), functions[5], number = js_int32(1);
    static const char *const sources[] = { small, large, small, small, without_caches };
    for (size_t i = 0; i < countof(functions); i++) {
        functions[i] = JS_Eval(realm, sources[i], strlen(sources[i]), "room.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_IsFunction(realm, functions[i]));
    }
    FILE *log = t2_log;
    JSValue refused = JS_Eval(realm, small, strlen(small), "room.js", JS_EVAL_TYPE_GLOBAL);
    CHECK((t2_log = tmpfile()) != NULL && t2_reserve(other));
    other->t2_region->code_used = other->t2_region->memory.code_size;
    JS_FreeValue(realm, JS_Call(realm, refused, JS_UNDEFINED, 1, vc(&o)));
    CHECK(!is_translated(refused) && !other->t2_region);
    JS_FreeValue(realm, refused);
    for (size_t i = 0; i < countof(functions); i++) {
        if (i == 1)
            CHECK(t2_take_block(other, other->t2_region->memory.code_size - other->t2_region->code_used - LEFT, 0));
        if (i == 2)
            CHECK(t2_take_block(other, 16, other->t2_region->memory.data_size / 2));
        if (i == 3)
            CHECK(t2_take_block(other, 16, other->t2_region->memory.data_size - other->t2_region->data_used - sizeof(T2Block) - 100));
        size_t code_used = other->t2_region ? other->t2_region->code_used : 0, data_used = other->t2_region ? other->t2_region->data_used : 0;
        JSValue args[2] = { i == 4 ? number : o, number }, ret = JS_Call(realm, functions[i], JS_UNDEFINED, 2, vc(args));
        CHECK(!JS_IsException(ret));
        JS_FreeValue(realm, ret);
        CHECK(is_translated(functions[i]) == (i != 1 && i != 3));
        CHECK(i != 1 || other->t2_region->data_used == data_used);
        CHECK(!other->t2_native_off && other->t2_region->code_used >= code_used);
    }
    char line[256];
    int told = 0;
    for (rewind(t2_log); fgets(line, sizeof(line), t2_log);)
        told += !strncmp(line, "no room\t", 8);
    CHECK(told == 2);
    fclose(t2_log);
    t2_log = log;
    for (size_t i = 0; i < countof(functions); i++)
        JS_FreeValue(realm, functions[i]);
    JS_FreeValue(realm, o);
    JS_FreeContext(realm);
    JS_FreeRuntime(other);
    CHECK(JS_GetJITReservedBytes() == reserved && !t2_large_is_taken);
    t2_large_is_taken = was_taken;
}

#ifdef __linux__
/// Where a system refuses to make memory executable, the interpreter does all of it.
static void without_new_code(void)
{
    enum { SET_MDWE = 65, REFUSE_EXEC_GAIN = 1, CANNOT = 2 };
    fflush(stdout);
    pid_t child = fork();
    if (child == 0) {
        JS_SetMaxStackSize(rt, 6 << 20);
        rt->t2_region = NULL;
        if (prctl(SET_MDWE, REFUSE_EXEC_GAIN, 0, 0, 0))
            _exit(CANNOT);
        bool is_off = !t2_is_on(rt) && holds("(function later(n) { return n ? later(n - 1) + 1 : 0 })(50) === 50") && !rt->t2_region;
        _exit(is_off ? 0 : 1);
    }
    int status = 0;
    CHECK(waitpid(child, &status, 0) == child);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) != 1);
}
#endif

#ifdef __APPLE__
/// The question before the first machine code: a wrong answer and an instruction that does not exist are a no, and the handlers of the program
/// are there again afterwards. Where the system runs only signed code, the interpreter does all of it.
static void new_code_is_asked_for(void)
{
    static const uint32_t old[2][2] = { { 0x52800540, 0xd65f03c0 }, { 0x52800540, 0xd65f03c0 } };
    static const uint32_t none[2][2] = { { 0, 0 }, { 0, 0 } };
    struct sigaction mine = { .sa_handler = SIG_IGN }, before, now;
    sigaction(SIGILL, &mine, &before);
    CHECK(!t2_only_signed_code_runs() && t2_new_code_runs());
    CHECK(t2_code_answers(t2_asking_code) && !t2_code_answers(old) && !t2_code_answers(none) && t2_code_answers(t2_asking_code));
    sigaction(SIGILL, &before, &now);
    CHECK(now.sa_handler == SIG_IGN);
    t2_new_code_answered = false;
    JSRuntime *other = JS_NewRuntime();
    JSContext *realm = JS_NewContext(other);
    static const char program[] = "(function later(n) { return n ? later(n - 1) + 1 : 0 })(50)";
    JSValue said = JS_Eval(realm, program, sizeof(program) - 1, "later", JS_EVAL_TYPE_GLOBAL);
    CHECK(!t2_is_on(other) && !other->t2_region && JS_IsNumber(said) && JS_VALUE_GET_INT(said) == 50);
    JS_FreeContext(realm);
    JS_FreeRuntime(other);
    t2_new_code_answered = true;
}
#endif

static int stop(JSContext *realm, void *opaque)
{
    return 1;
}

/// The engine asks whether to stop at every place it can. Wherever the answer is yes, the frames that were there before are the ones that are left.
static void a_stop_leaves_no_frame(void)
{
    js("globalThis.fails = (a, b) => { const held = { a, b }; if (a) throw held; return held }; globalThis.tries = () => { fails({}, []); }; undefined");
    for (int i = 0; i < 4; i++)
        js("try { tries() } catch {}");
    JSValue tries = JS_GetPropertyStr(ctx, ctx->global_obj, "tries");
    JSStackFrame *before = rt->current_stack_frame;
    JS_SetInterruptHandler(rt, stop, NULL);
    for (int polls = 1; polls < 12; polls++) {
        ctx->interrupt_counter = polls;
        JSValue ret = JS_Call(ctx, tries, JS_UNDEFINED, 0, NULL);
        CHECK(JS_IsException(ret) && rt->current_stack_frame == before);
        rt->current_stack_frame = before;
        JS_FreeValue(ctx, JS_GetException(ctx));
    }
    JS_SetInterruptHandler(rt, NULL, NULL);
    JS_FreeValue(ctx, tries);
    js("delete globalThis.fails; delete globalThis.tries");
}

/// The interpreter asks at each jump, and a loop can end with a conditional one. Each loop is translated before anybody wants to stop it.
static void every_loop_can_be_stopped(void)
{
    static const char *const loops[] = {
        "n => { while (n > 0) n--; }",
        "n => { for (; n; ) n--; }",
        "n => { do { n--; } while (n); }",
        "n => { do { n--; } while (n > 0); }",
        "n => { do { n--; } while (!(n <= 0)); }",
        "n => { let zero = 0; do { n--; } while (n !== zero); }",
        "n => { do { n--; } while (n === 0 ? null : n); }",
        "n => { do { n--; if (n & 1) continue; } while (typeof (n || undefined) !== 'undefined'); }",
        "n => { do { n--; } while (n & 0x7fffffff); }",
    };
    for (size_t i = 0; i < countof(loops); i++) {
        JSValue loop = JS_Eval(ctx, loops[i], strlen(loops[i]), "loop.js", JS_EVAL_TYPE_GLOBAL);
        JSValue few = js_int32(3), many = js_int32(200000);
        CHECK(JS_IsUndefined(JS_Call(ctx, loop, JS_UNDEFINED, 1, vc(&few))));
        CHECK(JS_IsUndefined(JS_Call(ctx, loop, JS_UNDEFINED, 1, vc(&few))));
        CHECK(JS_VALUE_GET_OBJ(loop)->u.func.function_bytecode->t2 != NULL);
        JS_SetInterruptHandler(rt, stop, NULL);
        bool is_stopped = JS_IsException(JS_Call(ctx, loop, JS_UNDEFINED, 1, vc(&many)));
        JS_SetInterruptHandler(rt, NULL, NULL);
        CHECK(is_stopped);
        if (!is_stopped)
            printf("     %s\n", loops[i]);
        JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeValue(ctx, loop);
    }
}

/// One call is not enough for a translation here, so only the turns of the loop can cause it.
static void a_loop_is_translated_while_it_runs(void)
{
    static const char *const loops[] = {
        "() => { let n = 0; while (n < 2000) n++; return n; }",
        "() => { let n = 0; do { n++; } while (n < 2000); return n; }",
        "() => { let n = 0; do { n++; } while (!(n === 2000)); return n; }",
        "() => { let n = 0; do { n++; } while (!(n >= 2000 && n)); return n; }",
    };
    translate_after(1000);
    for (size_t i = 0; i < countof(loops); i++) {
        JSValue loop = JS_Eval(ctx, loops[i], strlen(loops[i]), "loop.js", JS_EVAL_TYPE_GLOBAL);
        JSFunctionBytecode *b = JS_VALUE_GET_OBJ(loop)->u.func.function_bytecode;
        JSValue ret = JS_Call(ctx, loop, JS_UNDEFINED, 0, NULL);
        CHECK(JS_VALUE_GET_TAG(ret) == JS_TAG_INT && JS_VALUE_GET_INT(ret) == 2000);
        CHECK(b->t2 != NULL && b->t2_calls == 1 && b->t2_loops == T2_LOOPS_BEFORE);
        JS_FreeValue(ctx, loop);
    }
    translate_after(1);
}

/// Keeps the operations of the last function that was translated, without the questions that only a debug build asks.
/// What a frame says about itself in the middle of a call, and its caller.
static int frames_seen;
static JSValue looks_at_frames(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv)
{
    for (JSStackFrame *frame = rt->current_stack_frame->prev_frame; frame; frame = frame->prev_frame) {
        JSFunctionBytecode *b = JS_GetFunctionBytecode(frame->cur_func);
        if (!b)
            continue;
        frames_seen += frame->t2_code != NULL;
        CHECK(!frame->t2_code || frame->t2_code == b->t2_own || (b->second && frame->t2_code == b->second->t2_own));
        CHECK(b->t2 == (b->second ? b->second->t2_own : b->t2_own) && js_code_of(frame) == (frame->t2_code ? frame->t2_code->b : b));
        b = js_code_of(frame);
        CHECK(!frame->cur_pc || (frame->cur_pc >= b->byte_code_buf && frame->cur_pc <= b->byte_code_buf + b->byte_code_len));
    }
    return js_int32(frames_seen);
}

static void a_frame_says_which_code_it_runs(void)
{
    give("look", lk_own(ctx, JS_NewCFunction(ctx, looks_at_frames, "look", 0)));
    for (int calls = 0; calls < 3; calls++) {
        translate_after(calls == 2 ? 3 : calls);
        frames_seen = 0;
        js("globalThis.order = []; (() => {"
           "const deep = n => n ? deep(n - 1) : look(); class A { constructor() { this.seen = look(); } } class B extends A { constructor() { super(); look(); } }"
           "const loops = n => { let sum = 0; for (let i = 0; i < n; i++) sum += look() > -1; return sum; }, fails = () => { try { look(); throw 1; } catch { look(); return 2; } finally { look(); } };"
           "function* gives() { look(); yield 1; look(); yield* [2, 3]; look(); } const waits = async n => { look(); await n; look(); for await (const x of [1, 2]) look(); return n; };"
           "for (let i = 0; i < 6; i++) { deep(5); new B(); order.push(loops(i * 200), fails(), [...gives()].length, [3, 1, 2].map(x => (look(), x)).length, `${{ toString() { look(); return 't'; } }}`); waits(i).then(v => order.push(v)); }"
           "})(); undefined");
        for (JSContext *any; JS_ExecutePendingJob(rt, &any) > 0;) { }
        CHECK(holds("order.length === 36 && order.slice(0, 10).join() === '0,2,3,3,t,200,2,3,3,t' && order.slice(30).join() === '0,1,2,3,4,5'"));
        CHECK((frames_seen > 0) == (calls != NEVER));
    }
    translate_after(1);
    js("delete globalThis.look; delete globalThis.order");
}

/// Runs are counted until the function is judged, and never again. Whoever is in the middle of it goes on. Nobody is watched here: that takes more runs.
static void a_function_is_judged_once(void)
{
    const uint32_t before = t2_runs_before;
    t2_runs_before = 5;
    t2_makes_second = false;
    translate_after(1);
    js("globalThis.judged = n => n ? judged(n - 1) + 1 : 0; judged(3)");
    const T2Code *code = code_of("judged");
    CHECK(code->runs_left == 1 && code->start == code->base);
    CHECK(holds("judged(0) === 0") && code->runs_left == 0 && code->start > code->base && code->start == (const char *)t2_entry((T2Code *)code, 0));
    const char *start = code->start;
    CHECK(holds("judged(50) === 50 && [1, 2, 3].map(n => judged(n)).join() === '1,2,3'") && code->runs_left == 0 && code->start == start);
    js("globalThis.inTheMiddle = (n, text) => { let own = text + n; for (let i = 0; i < 3; i++) own += i; return n ? own + inTheMiddle(n - 1, text) : own; }; undefined");
    CHECK(holds("inTheMiddle(9, 'x') === 'x9012x8012x7012x6012x5012x4012x3012x2012x1012x0012'") && code_of("inTheMiddle")->start > code_of("inTheMiddle")->base);
    js("globalThis.seen = []; globalThis.waits = async n => { seen.push(n); await n; seen.push(-n); return n; }; globalThis.gives = function* (n) { yield n; yield n + 1; };"
       "globalThis.Point = class { constructor(x) { this.x = x; } }; for (let i = 1; i < 9; i++) { waits(i); seen.push([...gives(i)].join('+'), new Point(i).x); } undefined");
    for (JSContext *any; JS_ExecutePendingJob(rt, &any) > 0;) { }
    CHECK(holds("seen.length === 32 && seen.slice(0, 6).join() === '1,1+2,1,2,2+3,2' && seen.slice(24).join() === '-1,-2,-3,-4,-5,-6,-7,-8'"));
    CHECK(code_of("waits")->start > code_of("waits")->base && code_of("gives")->start > code_of("gives")->base && code_of("Point")->start > code_of("Point")->base);
    js("globalThis.turns = n => { let sum = 0; for (let i = 0; i < n; i++) sum += i; return sum; }; turns(3000)");
    CHECK(code_of("turns")->runs_left >= 4 && holds("turns(10) === 45"));
    t2_runs_before = before;
    t2_makes_second = true;
    js("for (const name of ['judged', 'inTheMiddle', 'seen', 'waits', 'gives', 'Point', 'turns']) delete globalThis[name]; 0");
}

static int listings_made;

/// The code of a global function. Nobody holds the function because of that.
static const JSFunctionBytecode *bytecode_of(const char *function)
{
    JSValue f = JS_Eval(ctx, function, strlen(function), "name.js", JS_EVAL_TYPE_GLOBAL);
    const JSFunctionBytecode *b = JS_VALUE_GET_OBJ(f)->u.func.function_bytecode;
    JS_FreeValue(ctx, f);
    return b;
}

/// Second listings soon: the third run is watched, and the next one judged.
static void second_after(uint32_t runs)
{
    t2_runs_before = runs;
    t2_runs_watched = runs < 100 ? 1 : 8;
    t2_runs_apart = runs < 100 ? 1 : 16;
    t2_runs_waited = runs < 100 ? 4 : 512;
}

/// What is said here of listings, and when a function gets one, holds for the first JIT alone. The second compiler asks for each listing once more, with notes in it.
static void second_compiler_is_on(bool is_on)
{
    static bool was_on;
    if (!is_on)
        was_on = j2_is_on;
    j2_is_on = is_on && was_on;
}

/// What stands in place of a call belongs to another function, and everybody who asks is told so. The listing goes with its function.
static void a_function_stands_in_place_of_its_call(void)
{
    second_compiler_is_on(false);
    second_after(3);
    translate_after(1);
    listings_made = 0;
    js("'use strict'; globalThis.sum = (a, b) => a + b; globalThis.twice = (a, b) => sum(a, b) * 2; twice(1, 2) + twice(3, 4); 0");
    const JSFunctionBytecode *sum = bytecode_of("sum"), *twice = bytecode_of("twice");
    CHECK(twice->t2->watched == 0);
    CHECK(holds("twice(5, 6) === 22") && twice->t2->watched == 1 && !twice->second);
    CHECK(holds("twice(5, 6) === 22") && listings_made == 1);
    CHECK(twice->second && twice->second->parts->count == 2 && twice->second->parts->list[1].code == sum && twice->t2 == twice->second->t2_own && twice->t2_own->b == twice);
    CHECK(!strcmp(operations, "get_var dup dup jncode add_ss free free free move mul_si return call loop"));
    CHECK(holds("twice(7, 8) === 30 && twice('a', 1) !== twice('a', 1) && ((sum = (a, b) => a - b), twice(7, 8) === -2) && ((sum = Math.max), twice(7, 8) === 16)") && listings_made == 1);
    js("sum = undefined; globalThis.text = (() => { try { return twice(1, 2); } catch (e) { return e.message; } })(); 0");
    CHECK(holds("text === \"sum is not a function. (In 'sum(a, b)', 'sum' is undefined)\""));

    js("'use strict'; globalThis.plus = (k => n => n + k)(3); globalThis.uses = n => plus(n); for (let i = 0; i < 4; i++) uses(i); 0");
    CHECK(!strcmp(operations, "get_var dup jncode ref_of add_ss free free move return call loop"));
    CHECK(holds("uses(4) === 7 && ((plus = (k => n => n * k)(4)), uses(4) === 16)"));
    js("'use strict'; globalThis.sloppy = new Function('return typeof this'); globalThis.closure = (() => { let n = 0; return () => ++n; })(); globalThis.gives = n => () => n; globalThis.long = new Function('a', '\"use strict\"; return a' + ' + a'.repeat(400));"
       "globalThis.own = n => n ? own(n - 1) : 0; globalThis.waits = async a => a; globalThis.many = a => [sloppy(), closure(), gives(a), long(a), waits(a)]; for (let i = 0; i < 9; i++) { many(i); own(i); } 0");
    CHECK(!bytecode_of("many")->second && !bytecode_of("own")->second && bytecode_of("many")->t2->start > bytecode_of("many")->t2->base);

    t2_makes_second = false;
    js("'use strict'; globalThis.sum = (a, b) => a + b; globalThis.never = (a, b) => sum(a, b); for (let i = 0; i < 9; i++) never(i, i); 0");
    CHECK(!bytecode_of("never")->second && !bytecode_of("never")->t2->watched);
    t2_makes_second = true;
    second_after(T2_RUNS_BEFORE);
    js("for (const name of ['sum', 'twice', 'text', 'plus', 'uses', 'gives', 'sloppy', 'closure', 'long', 'own', 'waits', 'many', 'never']) delete globalThis[name]; 0");
    second_compiler_is_on(true);
}

static int seen_counters[3];
static JSValue looks_at_the_counter(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv)
{
    enum { BEFORE, AFTER, STOPS, STOPS_AND_COLLECTS, ASKS };
    int which = JS_VALUE_GET_INT(argv[0]);
    if (which <= AFTER)
        seen_counters[which] = realm->interrupt_counter;
    if (which == STOPS || which == STOPS_AND_COLLECTS)
        realm->interrupt_counter = JS_INTERRUPT_NOW;
    if (which == STOPS_AND_COLLECTS)
        JS_RunGC(rt);
    return which == ASKS && __js_poll_interrupts(realm) ? JS_EXCEPTION : JS_UNDEFINED;
}

static int times_asked;
static int counts_questions(JSContext *realm, void *opaque) { times_asked++; return 0; }

/// How often the host is asked while a function turns so often, in its third run.
static int questions_of(const char *name, bool is_watched, const char *turns)
{
    char source[256];
    t2_makes_second = is_watched;
    snprintf(source, sizeof(source), "'use strict'; globalThis.%s = n => { inner(n); let sum = 0; for (let i = 0; i < n; i++) sum += i; return sum; }; %s(1); %s(1); 0", name, name, name);
    js(source);
    times_asked = 0;
    ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT;
    JS_SetInterruptHandler(rt, counts_questions, NULL);
    snprintf(source, sizeof(source), "%s(%s); 0", name, turns);
    js(source);
    JS_SetInterruptHandler(rt, NULL, NULL);
    CHECK(bytecode_of(name)->t2->watched == is_watched);
    snprintf(source, sizeof(source), "delete globalThis.%s", name);
    js(source);
    t2_makes_second = true;
    return times_asked;
}

/// A name of a script is hidden from the functions of the runtime that are written in JavaScript, and the frame says which of the two asks. So neither goes
/// into the other.
static void a_function_of_the_runtime_stands_in_no_script(void)
{
    second_after(3);
    translate_after(1);
    js("'use strict'; const onlyOfTheScript = 7; let ofBoth = 2; globalThis.ofBoth = 1; Object.assign(globalThis, { reads: n => n + onlyOfTheScript, readsBoth: n => n + ofBoth, asks: n => reads(n), asksBoth: n => readsBoth(n), asksToo: n => readsBoth(n) }); 0");
    ((JSFunctionBytecode *)bytecode_of("readsBoth"))->is_builtin = 1;
    ((JSFunctionBytecode *)bytecode_of("asks"))->is_builtin = 1;
    ((JSFunctionBytecode *)bytecode_of("asksToo"))->is_builtin = 1;
    js("for (let i = 0; i < 9; i++) { asks(i); asksBoth(i); asksToo(i); } 0");
    CHECK(!bytecode_of("asks")->second && !bytecode_of("asksBoth")->second && bytecode_of("asksToo")->second);
    CHECK(holds("asks(1) === 8 && asksBoth(1) === 2 && asksToo(1) === 2"));
    second_after(T2_RUNS_BEFORE);
    js("for (const name of ['reads', 'readsBoth', 'asks', 'asksBoth', 'asksToo']) delete globalThis[name]; 0");
}

/// A recursion gets as deep while its runs are watched as before and after that. The stack is so small here that most of its levels are watched.
static void a_watched_run_needs_no_more_of_the_stack(void)
{
    static const char measures[] = "(() => { const down = (ends, n = 0) => { try { return ends() ? n : down(ends, n + 1); } catch { return n; } }; return Math.min(...[1, 2, 3, 4].map(() => down(() => false))); })()";
    char source[400];
    const size_t stack = rt->stack_size;
    JS_SetMaxStackSize(rt, 1600 << 10);
    translate_after(1);
    t2_makes_second = false;
    snprintf(source, sizeof(source), "globalThis.usualDepth = %s; 0", measures);
    js(source);
    t2_makes_second = true;
    second_after(100);
    snprintf(source, sizeof(source), "usualDepth > 200 && %s > usualDepth * 0.9", measures);
    CHECK(holds(source));
    JS_SetMaxStackSize(rt, stack);
    second_after(T2_RUNS_BEFORE);
    js("delete globalThis.usualDepth; 0");
}

static JSValue names_the_script(JSContext *caller, JSValueConst receiver, int argc, JSValueConst *argv)
{
    JSAtom script = js_running_script(caller);
    JSValue name = JS_AtomToString(caller, script);
    JS_FreeAtom(caller, script);
    return name;
}

/// The script that runs is that of the function that has gone in, and not that of its caller. `import()` in a text for `eval` starts from there.
static void the_script_that_runs_is_that_of_the_function(void)
{
    static const char inner[] = "'use strict'; globalThis.asksInner = () => nameOfScript() + ''; 0";
    static const char outer[] = "'use strict'; globalThis.asksBothScripts = () => asksInner() + '|' + nameOfScript(); for (let i = 0; i < 9; i++) asksBothScripts(); 0";
    second_after(3);
    translate_after(1);
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "nameOfScript", JS_NewCFunction(ctx, names_the_script, "nameOfScript", 0));
    JS_FreeValue(ctx, global);
    JS_FreeValue(ctx, JS_Eval(ctx, inner, sizeof(inner) - 1, "inner.js", JS_EVAL_TYPE_GLOBAL));
    JS_FreeValue(ctx, JS_Eval(ctx, outer, sizeof(outer) - 1, "outer.js", JS_EVAL_TYPE_GLOBAL));
    CHECK(bytecode_of("asksBothScripts")->second && holds("asksBothScripts() === 'inner.js|outer.js'"));
    second_after(T2_RUNS_BEFORE);
    js("for (const name of ['nameOfScript', 'asksInner', 'asksBothScripts']) delete globalThis[name]; 0");
}

/// Watching a function takes the counter of interrupts away from its calls. It comes back, nothing is lost of it, and a stop that somebody wants comes at
/// once. A collection lets go of all notes, and the function is watched anew.
static void a_watched_run_gives_the_counter_back(void)
{
    second_after(3);
    translate_after(1);
    give("counter", lk_own(ctx, JS_NewCFunction(ctx, looks_at_the_counter, "counter", 1)));
    js("'use strict'; globalThis.inner = n => n + 1; globalThis.outer = n => { counter(0); let sum = 0; for (let i = 0; i < 50; i++) sum += inner(i); return sum; }; globalThis.after = () => { counter(1); }; outer(1); outer(1); 0");
    ctx->interrupt_counter = 5000;
    js("outer(1); after(); 0");
    CHECK(seen_counters[0] == 1 && seen_counters[1] > 4700 && seen_counters[1] < 4950);
    CHECK(rt->t2_watch && !rt->t2_watch->ctx && bytecode_of("outer")->t2->watched == 1);
    JS_RunGC(rt);
    CHECK(!rt->t2_watch && bytecode_of("outer")->t2->watched == 0 && !bytecode_of("outer")->second);
    js("outer(1); outer(1); 0");
    CHECK(bytecode_of("outer")->second != NULL && holds("outer(1) === 1275"));

    static const char *const stops[] = { "ends(2)", "ends(3)", "ends(4)" };
    for (size_t i = 0; i < countof(stops); i++) {
        ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT;
        js("'use strict'; globalThis.turns = 0; globalThis.ends = n => { inner(n); if (n) counter(n); while (n) turns++; }; ends(0); ends(0); 0");
        JS_SetInterruptHandler(rt, stop, NULL);
        JSValue ret = JS_Eval(ctx, stops[i], strlen(stops[i]), "ends.js", JS_EVAL_TYPE_GLOBAL);
        JS_SetInterruptHandler(rt, NULL, NULL);
        CHECK(JS_IsException(ret));
        JS_FreeValue(ctx, JS_GetException(ctx));
        CHECK(holds("turns < 3"));
    }
    js("'use strict'; globalThis.short = n => inner(n); short(1); short(1); short(1); 0");
    CHECK(rt->t2_watch && rt->t2_watch->ctx == ctx);
    ctx->interrupt_counter = JS_INTERRUPT_NOW;
    JS_RunGC(rt);
    CHECK(ctx->interrupt_counter == JS_INTERRUPT_NOW);
    ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT;

    int today = questions_of("turnsToday", false, "200000"), watched = questions_of("turnsWatched", true, "200000");
    CHECK(today >= 19 && today <= 21 && watched >= today - 1 && watched <= today + 1);

    JSContext *other = JS_NewContext(rt);
    static const char last[] = "'use strict'; const inner = n => n, outer = n => inner(n); outer(1); outer(2); outer(3);";
    JS_FreeValue(other, JS_Eval(other, last, strlen(last), "last.js", JS_EVAL_TYPE_GLOBAL));
    CHECK(rt->t2_watch && rt->t2_watch->ctx == other);
    JS_FreeContext(other);
    JS_RunGC(rt);
    CHECK(!rt->t2_watch);
    second_after(T2_RUNS_BEFORE);
    js("for (const name of ['counter', 'inner', 'outer', 'after', 'turns', 'ends', 'short']) delete globalThis[name]; 0");
}

/// Second listings come out of one purse. When it is empty nobody gets one, and when a function goes, the others are asked again.
static void second_listings_have_one_purse(void)
{
    second_compiler_is_on(false);
    second_after(3);
    translate_after(1);
    JS_RunGC(rt);
    size_t before = rt->t2_second_bytes;
    js("'use strict'; globalThis.small = n => n + 1; globalThis.first = new Function('small', '\"use strict\"; return n => small(n) * 2')(small); for (let i = 0; i < 5; i++) first(i); 0");
    CHECK(bytecode_of("first")->second && rt->t2_second_bytes == before + bytecode_of("first")->second->t2_own->native_size);
    t2_second_room = rt->t2_second_bytes;
    js("globalThis.late = new Function('small', '\"use strict\"; return n => small(n) * 3')(small); for (let i = 0; i < 9; i++) late(i); 0");
    const T2Code *late = bytecode_of("late")->t2;
    CHECK(!bytecode_of("late")->second && late->waits_for_room && late->start > late->base);
    js("first = undefined; 0");
    JS_RunGC(rt);
    CHECK(rt->t2_second_bytes == before && rt->t2_has_room_again);
    js("globalThis.other = n => ({ n }); for (let i = 0; i < 5; i++) other(i); for (let i = 0; i < 9; i++) late(i); 0");
    CHECK(bytecode_of("late")->second && !rt->t2_has_room_again && holds("late(4) === 15"));
    t2_second_room = T2_SECOND_ROOM;

    js("'use strict'; globalThis.long = new Function('a', '\"use strict\"; return a' + ' + a'.repeat(200)); globalThis.often = a => long(a); globalThis.seldom = a => a < 0 ? long(a) : small(a); 0");
    second_after(100);
    js("for (let i = 0; i < 400; i++) { often(i); seldom(i % 200 === 199 ? -1 : i); } 0");
    CHECK(bytecode_of("often")->second && bytecode_of("seldom")->second && bytecode_of("seldom")->second->parts->count == 2);
    CHECK(holds("often(1) === 201 && seldom(-1) === -201 && seldom(1) === 2"));
    js("'use strict'; globalThis.again = a => long(a); globalThis.turns = a => { let sum = 0; for (let i = 0; i < 8; i++) sum += long(a); return sum; }; for (let i = 0; i < 400; i++) { again(i); turns(i); } 0");
    CHECK(bytecode_of("long")->t2_own->is_taken && !bytecode_of("again")->second && bytecode_of("turns")->second && holds("again(1) === 201 && turns(1) === 1608"));
    second_after(T2_RUNS_BEFORE);
    js("for (const name of ['small', 'first', 'late', 'other', 'long', 'often', 'seldom', 'again', 'turns']) delete globalThis[name]; 0");
    second_compiler_is_on(true);
}

/// Listings with loops take a quarter of the room at most, so that long callbacks leave some for the functions beside them.
static void loops_leave_room_for_others(void)
{
    second_after(3);
    translate_after(1);
    size_t before = rt->t2_loop_bytes;
    js("'use strict'; globalThis.makes = text => new Function('small', '\"use strict\"; return l => ' + text)(n => n + 1); globalThis.first = makes('l.map(x => x + 1)'); for (let i = 0; i < 5; i++) first([1, 2]); 0");
    CHECK(bytecode_of("first")->second && t2_has_loop(bytecode_of("first")->second) && rt->t2_loop_bytes == before + bytecode_of("first")->second->t2_own->native_size);
    t2_second_room = T2S_LOOPS_PART * rt->t2_loop_bytes;
    js("globalThis.late = makes('l.map(x => x + 2)'); globalThis.both = makes('l.map(x => x + 3).length + small(l.length)'); for (let i = 0; i < 9; i++) { late([1, 2]); both([1, 2]); } 0");
    CHECK(!bytecode_of("late")->second && bytecode_of("both")->second && !t2_has_loop(bytecode_of("both")->second));
    CHECK(holds("late([1, 2]).join() === '3,4' && both([1, 2]) === 5"));
    js("first = undefined; 0");
    JS_RunGC(rt);
    CHECK(rt->t2_loop_bytes == before);
    js("globalThis.after = makes('l.map(x => x + 4)'); for (let i = 0; i < 9; i++) after([1, 2]); 0");
    CHECK(bytecode_of("after")->second && t2_has_loop(bytecode_of("after")->second) && holds("after([1, 2]).join() === '5,6'"));
    t2_second_room = T2_SECOND_ROOM;
    second_after(T2_RUNS_BEFORE);
    js("for (const name of ['makes', 'first', 'late', 'both', 'after']) delete globalThis[name]; 0");
}

/// A function that goes in takes along what its own calls have met, whether it has a second listing of its own or not. Nobody goes into himself.
static void functions_stand_inside_of_each_other(void)
{
    second_after(3);
    translate_after(1);
    js("'use strict'; globalThis.one = n => n + 1; globalThis.two = n => one(n) + one(n); globalThis.three = n => two(n) * 2; Object.assign(globalThis, { where: n => { if (n) throw new Error('here'); return 1; }, deep1: n => where(n) + 1, deep2: n => deep1(n) + 1 });"
       "globalThis.even = n => n === 0 || odd(n - 1); globalThis.odd = n => n !== 0 && even(n - 1); 0");
    js("for (let i = 0; i < 6; i++) two(i); for (let i = 0; i < 6; i++) three(i); for (let i = 0; i < 6; i++) deep2(0); for (let i = 0; i < 6; i++) even(4); 0");
    const JSParts *parts = bytecode_of("three")->second->parts;
    CHECK(bytecode_of("two")->second->parts->count == 3 && parts->count == 4 && parts->list[1].code == bytecode_of("two") && parts->list[2].code == bytecode_of("one") && parts->list[2].parent == 1 && parts->list[3].parent == 1);
    CHECK(holds("three(4) === 20 && even(10) && !even(11) && odd(7)"));
    const JSFunctionBytecode *even = bytecode_of("even");
    for (int i = 1; even->second && i < even->second->parts->count; i++)
        CHECK(even->second->parts->list[i].code != even);
    CHECK(holds("(() => { try { deep2(1); } catch (e) { return e.stack.split('\\n').slice(0, 3).map(line => /at (\\w+)/.exec(line)?.[1]).join(); } })() === 'where,deep1,deep2'"));
    second_after(T2_RUNS_BEFORE);
    js("for (const name of ['one', 'two', 'three', 'where', 'deep1', 'deep2', 'even', 'odd']) delete globalThis[name]; 0");
}

/// Calls in an async function go in, those behind an `await` too, although more of its runs begin while the watched one waits. A frame that waits stays with
/// the listing that it was made for.
static void calls_in_an_async_function_go_in(void)
{
    second_after(3);
    translate_after(1);
    js("'use strict'; globalThis.got = []; globalThis.next = n => n + 1; Object.assign(globalThis, { fails: n => { if (n > 6) throw new Error('late'); return n; },"
       "waits: async n => { const a = next(n); await null; const b = next(a); await 0; return fails(next(b)) + a; } }); for (let i = 0; i < 4; i++) waits(i).then(v => got.push(v)); for (let i = 0; i < 3; i++) waits(0); 0");
    CHECK(!bytecode_of("waits")->second);
    for (JSContext *any; JS_ExecutePendingJob(rt, &any) > 0;) { }
    js("for (let i = 3; i < 5; i++) waits(i).then(v => got.push(v), e => got.push(e.stack.split('\\n')[1].trim().split(' ')[1])); 0");
    CHECK(bytecode_of("waits")->second && bytecode_of("waits")->second->parts->count == 5);
    for (JSContext *any; JS_ExecutePendingJob(rt, &any) > 0;) { }
    CHECK(holds("got.join() === '4,6,8,10,10,waits'"));

    js("'use strict'; globalThis.wide = n => { let a = n, b = a + 1, c = b + 1, d = c + 1, e = d + 1, f = e + 1, g = f + 1, h = g + 1, i = h + 1, j = i + 1, k = j + 1, l = k + 1, m = l + 1; return a + b + c + d + e + f + g + h + i + j + k + l + m; };"
       "globalThis.goesOn = n => wide(n) + next(n); globalThis.mayWait = async n => { await (wide(n) + next(n)); }; 0");
    for (int i = 0; i < 2; i++) {
        js("for (let i = 0; i < 5; i++) { goesOn(i); mayWait(i); } 0");
        for (JSContext *any; JS_ExecutePendingJob(rt, &any) > 0;) { }
    }
    CHECK(bytecode_of("goesOn")->second->parts->count == 3 && bytecode_of("mayWait")->second->parts->count == 2);
    CHECK(bytecode_of("mayWait")->second->stack_size <= bytecode_of("mayWait")->stack_size + T2S_MORE_WHEN_WAITING);

    js("'use strict'; globalThis.total = 0; globalThis.often = async n => { let sum = 0; for (let i = 0; i < n; i++) { await null; sum += next(i); } total += sum; }; for (let i = 0; i < 3; i++) often(1); often(200); 0");
    for (JSContext *any; JS_ExecutePendingJob(rt, &any) > 0;) { }
    CHECK(!rt->t2_watch->ctx && !bytecode_of("often")->second && holds("total === 20103"));
    js("for (let i = 0; i < 4; i++) often(1); often(200); 0");
    for (JSContext *any; JS_ExecutePendingJob(rt, &any) > 0;) { }
    CHECK(!rt->t2_watch->ctx && bytecode_of("often")->second->parts->count == 2 && holds("total === 40207"));
    second_after(T2_RUNS_BEFORE);
    js("for (const name of ['got', 'next', 'fails', 'waits', 'wide', 'goesOn', 'mayWait', 'often', 'total']) delete globalThis[name]; 0");
}

/// A variable without a value is an error of the realm that called the function. For one that stands in place of a call that is the realm around it.
static void an_unborn_variable_belongs_to_its_realm(void)
{
    static const char make[] = "(() => { 'use strict'; const inner = n => { if (n > 5) return x; let x = n; return x; }; return { inner, outer: n => inner(n) + 1 }; })()";
    static const char ask[] = "(() => { const seen = []; for (const f of [made.outer, made.inner]) for (let i = 0; i < 9; i++) try { f(i); } catch (e) { seen.push(e instanceof ReferenceError, e.message); } return seen.join(); })()";
    static const char right[] = "false,Cannot access 'x' before initialization.,false,Cannot access 'x' before initialization.,false,Cannot access 'x' before initialization.,"
                                "true,Cannot access 'x' before initialization.,true,Cannot access 'x' before initialization.,true,Cannot access 'x' before initialization.";
    second_after(3);
    for (int calls = 0; calls < 2; calls++) {
        translate_after(calls);
        JSContext *other = JS_NewContext(rt);
        JSValue made = JS_Eval(ctx, make, strlen(make), "make.js", JS_EVAL_TYPE_GLOBAL), global = JS_GetGlobalObject(other);
        JSValue outer = JS_GetPropertyStr(ctx, made, "outer");
        JS_SetPropertyStr(other, global, "made", made);
        JSValue seen = JS_Eval(other, ask, strlen(ask), "ask.js", JS_EVAL_TYPE_GLOBAL);
        const char *text = JS_ToCString(other, seen);
        CHECK(text && !strcmp(text, right));
        CHECK((JS_VALUE_GET_OBJ(outer)->u.func.function_bytecode->second != NULL) == (calls != NEVER));
        JS_FreeCString(other, text);
        JS_FreeValue(other, seen);
        JS_FreeValue(ctx, outer);
        JS_FreeValue(other, global);
        JS_FreeContext(other);
        JS_RunGC(rt);
    }
    second_after(T2_RUNS_BEFORE);
    translate_after(1);
}

/// All programs once more, each function with a second listing after a few calls. Two of the settings and fewer random programs: they had all of them above.
static void nothing_is_wrong_in_place_of_a_call(void)
{
    second_after(3);
    listings_made = 0;
    same_with_each_setting(inside, "inline.js", 0, 0);
    CHECK(listings_made > 50);
    listings_made = 0;
    same_with_each_setting(callbacks, "callbacks.js", 0, 0);
    CHECK(listings_made > 40);
    most_settings = 2;
    nothing_is_wrong_in_the_corners();
    nothing_is_wrong_with_the_literals();
    nothing_is_wrong_with_the_properties();
    no_condition_goes_wrong();
    what_is_lent_stays();
    nothing_is_wrong_in_the_loops();
    variables_hold_what_they_get();
    a_return_leaves_a_try();
    same_with_each_setting(names, "names.js", 9, STEPS);
    same_with_each_setting(programs, "random.js", 5000, PROGRAMS / 5);
    most_settings = SIZE_MAX;
    second_after(T2_RUNS_BEFORE);
}

static void note_operations(const T2Builder *t)
{
    static const char *const names[] = {
#define X_(name) [T2O_##name] = #name,
        T2_LIST(X_)
#undef X_
    };
    char *at = operations;
    *at = 0;
    const bool counts = t->words[0] == T2O_count;
    CHECK(counts == (!t->b->parts || (j2_is_on && t->b->func_kind == JS_FUNC_NORMAL)));
    listings_made += t->b->parts != NULL;
    for (uint32_t i = counts ? T2_WORDS : 0; i + T2_WORDS < t->word_count; i += T2_WORDS) {
        const uint64_t *word = t->words + i;
        if ((word[0] == T2O_helper && word[1] >> 32 > T2H_push_spread) || word[0] == T2O_note || word[0] == T2O_note_call)
            continue;
        size_t room = operations + sizeof(operations) - at;
        int length = snprintf(at, room, "%s%s", at == operations ? "" : " ", names[word[0]]);
        if (length < 0 || (size_t)length >= room)
            break;
        at += length;
    }
}

/// Which operations a function becomes. A thought of the translator that is no longer taken changes nothing that a script could see.
static const struct { const char *source, *operations; } becomes[] = {
    /// Conditions of several parts and questions about two values are jumps, and nothing is kept to be asked again.
    { "(a, b) => { if (a || b) return 1; return 2; }", "jtrue jntrue return_imm return_imm" },
    { "(a, b) => { if (!a || typeof a !== 'object') return 1; return 2; }", "jntrue jtype return_imm return_imm" },
    { "(k, o) => { if (k in o) return 1; return 2; }", "jnin return_imm return_imm" },
    { "(v, C) => { if (!(v instanceof C)) return 1; return 2; }", "jinstanceof return_imm return_imm" },
    { "(k, o) => k in o", "in return" },
    { "() => !0", "return_imm" },
    { "(a, b, c) => { if ((c = a) && b) return c; return b; }", "put_dup jntrue jntrue return_dup return_dup" },
    { "x => { if (x & 4) return 1; return 2; }", "jnand_si return_imm return_imm" },
    { "(x, y) => { if (x & 4 || !(y & 2)) return 1; return 2; }", "jand_si jand_si return_imm return_imm" },
    /// Where the value of the condition is wanted, a question that decides jumps to an end that knows it. A value of any kind stays where it is.
    { "x => x === 1 || x === 2 || x === 5", "jseq_si jseq_si int seq_ss return yes goto" },
    { "(x, y) => x > 1 && y < 5", "jngt_si int lt_ss return no goto" },
    { "(x, y) => !(x & 4) || y", "jnand_si dup return yes goto" },
    { "(x, y) => x || y", "dup jtrue free dup return" },
    /// A captured variable that is only looked at is lent, any other gets a count.
    { "captured => k => k in captured", "ref_lend in return" },
    { "captured => k => captured === k", "ref_lend seq_ss return" },
    { "captured => o => captured[o.x]", "ref get element return" },
    /// An element of a captured list is read where it is, and only asked if nobody keeps it.
    { "captured => k => captured[k]", "ref_element return" },
    { "captured => k => { if (captured[k] === null) return k; return captured; }", "jnref_element_null return_dup ref return" },
    { "captured => k => captured[k] === null", "ref_element is_tag return" },
    { "captured => k => captured[k]()", "ref element call_method return" },
    { "f => f(void 0, null, true, false)", "dup undefined null yes no call return" },
    { "() => {}", "return_undefined" },
    { "captured => f => f(captured)", "ref dup call return" },
    { "captured => k => captured + k", "ref add_ss return" },
    { "captured => o => captured === o.x", "ref get seq_ss return" },
    /// The first result of a variable goes straight there, the second one frees what is there.
    { "o => { const n = o.x; return n; }", "get return_dup" },
    { "o => { let n = o.x; n = o.y; return n; }", "get get put return_dup" },
    { "o => { o = o.x; return o; }", "get put return_dup" },
    { "o => { let n = o; return n; }", "dup return_dup" },
    { "o => { let n = o(); return n; }", "dup call move return_dup" },
    { "o => { let n, m = () => n; n = o.x; return m; }", "put_imm put_imm helper helper move get put return_dup" },
    /// A `return` inside of `try` stays in machine code, and its value goes over the mark of the handler at once.
    { "o => { try { return o.x; } catch { return 1; } }", "catch get return free catch return_imm helper raise" },
    { "o => { try { return o(); } catch { return o; } }", "catch dup call move return free catch return_dup helper raise" },
};

/// Whether two lists of operations are the same. Where a note stands behind an operation, its value does not go into its variable at once but with a `move`:
/// these do not count if `but_for_moves`.
static bool are_same_operations(const char *seen, const char *wanted, bool but_for_moves)
{
    while (*seen || *wanted) {
        const size_t length = strcspn(seen, " ");
        if (but_for_moves && length == 4 && !strncmp(seen, "move", 4)) {
            seen += length + (seen[length] == ' ');
            continue;
        }
        const size_t other = strcspn(wanted, " ");
        if (but_for_moves && other == 4 && !strncmp(wanted, "move", 4)) {
            wanted += other + (wanted[other] == ' ');
            continue;
        }
        if (length != other || strncmp(seen, wanted, length))
            return false;
        seen += length + (seen[length] == ' ');
        wanted += other + (wanted[other] == ' ');
    }
    return true;
}

static void functions_become(bool with_notes)
{
    const bool was_on = j2_is_on;
    j2_is_on = with_notes;
    translate_after(NEVER);
    for (size_t i = 0; i < countof(becomes); i++) {
        JSValue function = JS_Eval(ctx, becomes[i].source, strlen(becomes[i].source), "becomes.js", JS_EVAL_TYPE_GLOBAL);
        if (!strncmp(becomes[i].source, "captured", 8)) {
            JSValue inner = JS_Call(ctx, function, JS_UNDEFINED, 0, NULL);
            JS_FreeValue(ctx, function);
            function = inner;
        }
        t2_enabled = true;
        t2_translate(ctx, JS_VALUE_GET_OBJ(function)->u.func.function_bytecode);
        t2_enabled = false;
        bool is_right = are_same_operations(operations, becomes[i].operations, with_notes);
        CHECK(is_right);
        if (!is_right)
            printf("     %s\n     becomes %s\n     and not %s\n", becomes[i].source, operations, becomes[i].operations);
        JS_FreeValue(ctx, function);
    }
    translate_after(1);
    j2_is_on = was_on;
}

/// Notes stand between the operations and change none of them, but for a `move`.
static void functions_become_these_operations(void)
{
    functions_become(false);
    functions_become(true);
}

/// What the second compiler reads: which kinds of value came by at a place, and which function a call has met most. Parameters are noted while the runs are counted.
static void notes_say_what_came_by(void)
{
    const bool was_on = j2_is_on;
    j2_is_on = true;
    t2_makes_second = false;
    second_after(1 << 20);
    translate_after(1);
    js("globalThis.asked = 0; globalThis.same = v => (asked++, v); globalThis.other = v => (asked++, v); globalThis.noted = (v, f) => { asked++; return f(v); };"
       "noted(true, same); noted(true, same); undefined");
    const T2Code *code = bytecode_of("noted")->t2;
    const bool has_notes = code && code->met_count == 1 && code->note_count >= 3;
    CHECK(has_notes);
    if (!has_notes)
        goto done;
#define KIND(tag) (1u << ((tag) & 31))
    js("noted(true, same); undefined");
    CHECK(code->notes[0] == KIND(JS_TAG_BOOL));
    js("for (let i = 0; i < 9; i++) { noted(1, same); noted('text', same); noted(1.5, same); } undefined");
    CHECK(code->notes[0] == (KIND(JS_TAG_BOOL) | KIND(JS_TAG_INT) | KIND(JS_TAG_STRING) | KIND(JS_TAG_FLOAT64)));
    CHECK(code->notes[1] == KIND(JS_TAG_OBJECT));
    CHECK(code->mets[0].what == bytecode_of("same") && code->mets[0].times >= 27);
    js("for (let i = 0; i < 99; i++) noted(1, other); undefined");
    CHECK(code->mets[0].what == bytecode_of("other"));
    js("for (let i = 0; i < 999; i++) noted(1, Math.abs); undefined");
    CHECK(code->mets[0].what == &t2_no_script && code->mets[0].engine == JS_VALUE_GET_OBJ(lk_decode(js("Math.abs")))->u.cfunc.c_function.generic);
    js("for (let i = 0; i < 9; i++) noted(1, Array.isArray); undefined");
    CHECK(code->mets[0].what == &t2_no_script && code->mets[0].engine == &t2_no_script);
    js("for (let i = 0; i < 9999; i++) noted(1, same); undefined");
    CHECK(code->mets[0].what == bytecode_of("same"));
    JS_RunGC(rt);
    CHECK(!code->mets[0].what && !code->mets[0].engine && !code->mets[0].times && code->notes[1] == KIND(JS_TAG_OBJECT));
#undef KIND
done:
    js("for (const name of ['asked', 'same', 'other', 'noted']) delete globalThis[name]; 0");
    j2_is_on = was_on;
    t2_makes_second = true;
    second_after(T2_RUNS_BEFORE);
}

#if J2_IS_BUILT
static size_t bytes_now, most_bytes;
static void *counted(void *block)
{
    bytes_now += js__malloc_usable_size(block);
    if (bytes_now > most_bytes)
        most_bytes = bytes_now;
    return block;
}
static size_t counted_size(const void *block) { return js__malloc_usable_size(block); }
static void *counting_calloc(void *opaque, size_t count, size_t size) { return counted(calloc(count, size)); }
static void *counting_malloc(void *opaque, size_t size) { return counted(malloc(size)); }
static void counting_free(void *opaque, void *block)
{
    bytes_now -= js__malloc_usable_size(block);
    free(block);
}
static void *counting_realloc(void *opaque, void *block, size_t size)
{
    const size_t had = js__malloc_usable_size(block);
    void *made = realloc(block, size);
    if (made || !size)
        bytes_now -= had;
    return counted(made);
}

/// Runs a function with so many variables, loops inside of each other and conditions in each of them, and says how many bytes there were at once. `result` gets what it gave.
static size_t bytes_for(int vars, int loops, int conditions, bool in_the_second, double *result, bool *has_code, bool *is_given_up)
{
    static const JSMallocFunctions functions = { counting_calloc, counting_malloc, counting_free, counting_realloc, counted_size };
    const bool was_on = j2_is_on;
    char text[1024];
    j2_is_on = in_the_second;
    bytes_now = most_bytes = 0;
    JSRuntime *own = JS_NewRuntime2(&functions, NULL);
    JSContext *realm = JS_NewContext(own);
    snprintf(text, sizeof(text), "(() => { const n = %d, at = i => 'v' + i %% n; let body = ''; for (let k = 0; k < %d; k++) body = `for (let q${k} = 0; q${k} < 2; q${k}++) { ${body} ${Array.from({ length: %d }, (_, i) =>"
             "`if (${at(i)} > 1) ${at(i * 3 + k)} = ${[at(i * 7), 'x', '1.5'][i %% 3]};`).join(' ')} }`; return globalThis.f = new Function('x', `var ${Array.from({ length: n }, (_, i) => at(i))}; v1 = x; ${body} return +v1 + +v0;`); })()", vars, loops, conditions);
    JSValue f = JS_Eval(realm, text, strlen(text), "large.js", JS_EVAL_TYPE_GLOBAL);
    double sum = 0;
    for (int i = 0; i < 12; i++) {
        JSValue arg = js_int32(i), given = JS_Call(realm, f, JS_UNDEFINED, 1, (JSValueConst *)&arg);
        double number = 0;
        CHECK(!JS_IsException(given) && !JS_ToFloat64(realm, &number, given));
        sum += isnan(number) ? 1 : number;
        JS_FreeValue(realm, given);
    }
    const JSFunctionBytecode *b = JS_VALUE_GET_OBJ(f)->u.func.function_bytecode;
    const T2Code *code = b->second ? b->second->t2 : b->t2;
    *has_code = code && code->j2;
    *is_given_up = code && code->past && code->past->is_given_up;
    *result = sum;
    JS_FreeValue(realm, f);
    JS_FreeContext(realm);
    JS_FreeRuntime(own);
    CHECK(bytes_now == 0);
    j2_is_on = was_on;
    return most_bytes;
}
#endif

/// A full collection empties the places beside the code. The next guard fills its place again and goes on, also where the object is no value of the program but one that stands in the
/// code: the list of a tagged template, which is always the same.
static void a_constant_fills_its_place_again(void)
{
#if J2_IS_BUILT
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    j2_is_on = true;
    j2_runs_before = 2;
    second_after(2);
    translate_after(1);
    js("globalThis.asked = 0; globalThis.named = x => { asked++; return (list => list.raw)`a${x}b`; }; for (let i = 0; i < 60; i++) named(i); undefined");
    const JSFunctionBytecode *b = bytecode_of("named");
    const T2Code *code = b->second ? b->second->t2 : b->t2;
    CHECK(code && code->j2);
    for (int i = 0; i < 6; i++) {
        JS_RunGC(rt);
        const uint64_t before = rt->j2->exits;
        CHECK(holds("named(1)[1] === 'b' && named(2).length === 2"));
        CHECK(rt->j2->exits == before);
    }
    js("delete globalThis.named; delete globalThis.asked; undefined");
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
    j2_is_on = was_on;
#endif
}

/// A function of the engine answers compiled code directly, and the code does not leave for it. `unshift` and `shift` are the same functions as `push` and `pop` with another number: they do
/// not make it leave either. Another function in its place does, and is called.
static void the_engine_answers_directly(void)
{
#if J2_IS_BUILT
    static const struct { const char *body, *right, *replaces; } asked[] = {
        { "Array.isArray(list)", "true", "Array.isArray" }, { "(list.push(x), list.length > 1)", "true", "Array.prototype.push" }, { "(list.push(x), list.pop())", "7", "Array.prototype.pop" },
        { "'abc'.charCodeAt(1)", "98", "String.prototype.charCodeAt" }, { "'abc'.codePointAt(9)", "undefined", "String.prototype.codePointAt" }, { "Math.clz32(x)", "29", "Math.clz32" },
        { "Math.sign(x)", "1", "Math.sign" }, { "Math.imul(x, 3)", "21", "Math.imul" }, { "map.get(x)", "'seven'", "Map.prototype.get" }, { "map.has(x)", "true", "Map.prototype.has" },
        { "list.hasOwnProperty('length')", "true", "Object.prototype.hasOwnProperty" }, { "(list.unshift(x), list.shift())", "7", "Array.prototype.shift" },
    };
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    char text[512];
    j2_is_on = true;
    j2_runs_before = 2;
    second_after(2);
    translate_after(1);
    for (int i = 0; i < countof(asked); i++) {
        snprintf(text, sizeof(text), "globalThis.count = 0; globalThis.list = [1]; globalThis.map = new Map([[7, 'seven']]); globalThis.answers = new Function('x', `count++; const r = %s; return r;`);"
                 "for (let i = 0; i < 200; i++) { list.length = 1; list[0] = 1; answers(7); } undefined", asked[i].body);
        js(text);
        const JSFunctionBytecode *b = bytecode_of("answers");
        const T2Code *code = b->second ? b->second->t2 : b->t2;
        CHECK(code && code->j2);
        const uint64_t before = rt->j2->exits;
        snprintf(text, sizeof(text), "(() => { let r; for (let i = 0; i < 50; i++) { list.length = 1; list[0] = 1; r = answers(7); if (r !== %s) return false; } return true; })()", asked[i].right);
        const bool is_right = holds(text) && rt->j2->exits == before;
        CHECK(is_right);
        if (!is_right)
            printf("     %s: %llu exits\n", asked[i].body, (unsigned long long)(rt->j2->exits - before));
        snprintf(text, sizeof(text), "(() => { const was = %s; let met = 0; try { %s = function () { met++; return 7; }; answers(7); answers(7); } finally { %s = was; } return met === 2; })()", asked[i].replaces, asked[i].replaces, asked[i].replaces);
        CHECK(holds(text));
    }
    js("for (const name of ['count', 'list', 'map', 'answers']) delete globalThis[name]; undefined");
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
    j2_is_on = was_on;
#endif
}

/// `own.call(object, name)` is answered in the machine code whatever the variable is called: a call through `call` notes the function that is meant as well. Everything else that can lie
/// there leaves the code and is called.
static void a_borrowed_question_is_answered(void)
{
#if J2_IS_BUILT
    static const struct { const char *change, *right; } changes[] = {
        { "p = Object.prototype.propertyIsEnumerable", "true,false,true" }, { "p = a => a + '!'", "a!,b!,a!" }, { "p = { call: (a, b) => b + '?' }", "a?,b?,a?" },
        { "p = Object.assign(p.bind({ b: 1 }), {})", "false,true,false" }, { "p.call = () => 'mine'", "mine,mine,mine" }, { "Function.prototype.call = Function.prototype.apply", "TypeError" },
    };
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    char text[768];
    j2_is_on = true;
    j2_runs_before = 2;
    second_after(2);
    translate_after(1);
    js("globalThis.saved = Function.prototype.call; globalThis.count = 0; 0");
    for (int i = 0; i < countof(changes); i++) {
        js("globalThis.p = Object.prototype.hasOwnProperty; globalThis.item = { a: 1 }; globalThis.asks = new Function('o', 'k', `count++; return p.call(o, k);`); for (let i = 0; i < 200; i++) asks(item, i & 1 ? 'a' : 'b'); undefined");
        const JSFunctionBytecode *b = bytecode_of("asks");
        const T2Code *code = b->second ? b->second->t2 : b->t2;
        CHECK(code && code->j2 && code->met_count == 2 && code->mets[0].engine == js_object_hasOwnProperty && code->mets[1].engine == js_function_call);
        const uint64_t before = rt->j2->exits;
        CHECK(holds("(() => { for (let i = 0; i < 50; i++) if (!asks(item, 'a') || asks(item, 'b') || !asks([1], 'length') || asks(Object.create(item), 'a')) return false; return true; })()") && rt->j2->exits == before);
        CHECK(holds("asks([1], 0) && asks([1], '0') && asks('ab', 'length') && !asks(7, 'a') && asks(new Proxy(item, {}), 'a') && (() => { try { asks(null, 'a'); } catch (e) { return e.name === 'TypeError'; } })()"));
        snprintf(text, sizeof(text), "(() => { let seen; try { %s; seen = [asks(item, 'a'), asks(item, 'b'), asks(item, 'a')].join(); } catch (e) { seen = e.name; } finally { Function.prototype.call = saved; delete Object.prototype.hasOwnProperty.call; } return seen === '%s'; })()", changes[i].change, changes[i].right);
        const bool is_right = holds(text);
        CHECK(is_right);
        if (!is_right)
            printf("     %s\n", changes[i].change);
    }
    js("globalThis.p = Object.prototype.hasOwnProperty; globalThis.mark = Symbol('mark'); globalThis.item = { [mark]: 1 }; globalThis.give = v => (count++, v); globalThis.asks = new Function('o', 'k', `return p.call(give(o), give(k));`); for (let i = 0; i < 200; i++) asks(item, mark); undefined");
    const void *kept[] = { JS_VALUE_GET_PTR(lk_decode(js("item"))), JS_VALUE_GET_PTR(lk_decode(js("mark"))), JS_VALUE_GET_PTR(lk_decode(js("p"))) };
    int counts[countof(kept)];
    for (int i = 0; i < countof(kept); i++)
        counts[i] = JS_REF_COUNT(kept[i]);
    CHECK(holds("(() => { for (let i = 0; i < 50; i++) if (!asks(item, mark)) return false; return true; })()"));
    for (int i = 0; i < countof(kept); i++)
        CHECK(JS_REF_COUNT(kept[i]) == counts[i]);
    js("for (const name of ['saved', 'count', 'p', 'item', 'asks', 'mark', 'give']) delete globalThis[name]; undefined");
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
    j2_is_on = was_on;
#endif
}

/// `call` and `apply` are in no stack: not for a function that is interpreted, not from machine code, and not for `captureStackTrace`, which finds nothing to cut at them. `Reflect.apply` stays.
static void call_and_apply_are_not_in_the_stack(void)
{
    js("globalThis.tells = function tells() { return new Error('here').stack; }; globalThis.cuts = function cuts(f) { const o = {}; Error.captureStackTrace(o, f); return o.stack; };"
       "globalThis.names = text => text.split('\\n').map(line => /at (\\w+)/.exec(line)?.[1]).filter(Boolean).slice(0, 2).join();"
       "globalThis.byCall = function byCall() { return tells.call(null); }; globalThis.byApply = function byApply() { return tells.apply(null, []); }; globalThis.byReflect = function byReflect() { return Reflect.apply(tells, null, []); };"
       "globalThis.cutsCall = function cutsCall() { return cuts.call(null, Function.prototype.call); }; globalThis.cutsApply = function cutsApply() { return cuts.apply(null, [Function.prototype.apply]); }; 0");
    for (int i = 0; i < 2; i++) {
        CHECK(holds("names(byCall()) === 'tells,byCall' && names(byApply()) === 'tells,byApply' && names(byReflect()) === 'tells,apply'"));
        CHECK(holds("names(cutsCall()) === 'cuts,cutsCall' && names(cutsApply()) === 'cuts,cutsApply'"));
        CHECK(holds("(() => { try { [].reduce.call([]); } catch (e) { return names(e.stack).startsWith('reduce'); } })()"));
        js("for (let i = 0; i < 3000; i++) { byCall(); byApply(); byReflect(); cutsCall(); cutsApply(); } 0");
    }
    js("for (const name of ['tells', 'cuts', 'names', 'byCall', 'byApply', 'byReflect', 'cutsCall', 'cutsApply']) delete globalThis[name]; undefined");
}

/// `function.call(object, ...)` goes straight to the function: no exit, the same answers, no count lost. With other functions in its place too, and what is not a function of a script goes through C.
static void a_call_goes_straight(void)
{
#if J2_IS_BUILT
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    j2_is_on = true;
    j2_runs_before = 2;
    second_after(2);
    translate_after(1);
    js("globalThis.count = 0; globalThis.item = { id: 1 }; globalThis.kept = { id: 2 }; globalThis.saved = Function.prototype.call;"
       "globalThis.meant = new Function('a', 'b', 'c', `count++; for (let i = 0; i < 1; i++) count++; return [this && this.id, a, b, c].join();`);"
       "globalThis.strict = new Function('a', `'use strict'; count++; for (let i = 0; i < 1; i++) count++; return [this === undefined ? 'none' : typeof this, a].join();`);"
       "globalThis.through = new Function('f', 'o', 'a', `count++; return [f.call(o), f.call(o, a), f.call(o, a, 2, 3, 4), f.call(o, a, kept)].length + f.call(o, 1, 2);`);"
       "for (let i = 0; i < 300; i++) { meant(i); strict(i); } for (let i = 0; i < 300; i++) through(meant, item, kept); undefined");
    const JSFunctionBytecode *b = bytecode_of("through");
    const T2Code *code = b->second ? b->second->t2 : b->t2;
    CHECK(code && code->j2 && code->met_count >= 10 && code->mets[0].what == bytecode_of("meant") && code->mets[1].engine == js_function_call);
    CHECK(bytecode_of("meant")->t2 && bytecode_of("meant")->t2->j2);
    const void *held[] = { JS_VALUE_GET_PTR(lk_decode(js("item"))), JS_VALUE_GET_PTR(lk_decode(js("kept"))), JS_VALUE_GET_PTR(lk_decode(js("meant"))) };
    int counts[countof(held)];
    for (int i = 0; i < countof(held); i++)
        counts[i] = JS_REF_COUNT(held[i]);
    const uint64_t before = rt->j2->exits;
    CHECK(holds("(() => { for (let i = 0; i < 50; i++) if (through(meant, item, kept) !== '41,1,2,') return false; return true; })()") && rt->j2->exits == before);
    for (int i = 0; i < countof(held); i++)
        CHECK(JS_REF_COUNT(held[i]) == counts[i]);
    for (int i = 0; i < 2; i++) {
        CHECK(holds("through(strict, undefined, 1) === '4none,1' && through(strict, 'text', 1) === '4string,1' && through(meant, null, 1) === '4,1,2,' && through(meant, { id: 'x' }, 1) === '4x,1,2,'"));
        CHECK(holds("through(Math.max, null, 7) === 6 && through(Math.max.bind(null, 9), null, 7) === 13 && through(new Proxy(meant, {}), item, 7) === '41,1,2,'"));
        CHECK(holds("through((a, b, c, d) => a + '' + d, null, 7) === '41undefined' && through(function () { return arguments.length; }, null, 7) === 6 && through({ call: () => 5 }, null, 7) === 9"));
        CHECK(holds("[class { constructor() {} }, null, 5].map(f => { try { through(f, item, 1); } catch (e) { return e.name; } }).join() === 'TypeError,TypeError,TypeError'"));
        CHECK(holds("(() => { Function.prototype.call = function () { return 'struck'; }; try { return through(meant, item, 1) === '4struck'; } finally { Function.prototype.call = saved; } })()"));
        js("for (let i = 0; i < 300; i++) through([meant, strict, Math.max][i % 3], item, kept); undefined");
    }
    js("for (const name of ['count', 'item', 'kept', 'saved', 'meant', 'strict', 'through']) delete globalThis[name]; undefined");
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
    j2_is_on = was_on;
#endif
}

/// `function.apply(object, list)` goes straight to the function if the list is plain: with counts of its own for the values, because the function can empty the list. Every other list goes through C.
static void a_list_is_handed_on(void)
{
#if J2_IS_BUILT
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    j2_is_on = true;
    j2_runs_before = 2;
    second_after(2);
    translate_after(1);
    js("globalThis.count = 0; globalThis.item = { id: 1 }; globalThis.list = [item, 2]; globalThis.empties = false; globalThis.saved = Function.prototype.apply;"
       "globalThis.meant = new Function('a', 'b', 'c', `count++; for (let i = 0; i < 1; i++) if (empties) { list.length = 0; list[0] = 'new'; } return [this && this.id, a && a.id, b, c].join();`);"
       "globalThis.through = new Function('f', 'o', 'l', `count++; return f.apply(o, l);`);"
       "globalThis.all = new Function(Array.from({ length: 17 }, (_, i) => 'p' + i).join(), `count++; let s = 0; for (const p of [${Array.from({ length: 17 }, (_, i) => 'p' + i)}]) s += p | 0; return s;`); globalThis.counted = function () { return arguments.length; }; globalThis.rested = (...r) => (count++, r.length);"
       "for (let i = 0; i < 300; i++) { meant(i); all(i); rested(i); } for (let i = 0; i < 300; i++) through(meant, item, list); undefined");
    const JSFunctionBytecode *b = bytecode_of("through");
    const T2Code *code = b->second ? b->second->t2 : b->t2;
    CHECK(code && code->j2 && code->met_count == 2 && code->mets[0].what == bytecode_of("meant") && code->mets[1].engine == js_function_apply);
    const T2Code *entered = JS_VALUE_GET_OBJ(lk_decode(js("meant")))->u.func.function_bytecode->t2;
    CHECK(entered && entered->j2);
    const void *held[] = { JS_VALUE_GET_PTR(lk_decode(js("item"))), JS_VALUE_GET_PTR(lk_decode(js("list"))), JS_VALUE_GET_PTR(lk_decode(js("meant"))) };
    int counts[countof(held)];
    for (int i = 0; i < countof(held); i++)
        counts[i] = JS_REF_COUNT(held[i]);
    const uint64_t before = rt->j2->exits;
    CHECK(holds("(() => { for (let i = 0; i < 50; i++) if (through(meant, item, list) !== '1,1,2,') return false; return true; })()") && rt->j2->exits == before);
    CHECK(holds("through(meant, item, []) === '1,,,' && through(meant, item, [item, 2, 3, 4, 5]) === '1,1,2,3' && through(all, item, Array(16).fill(3)) === 48 && through(all, item, Array(17).fill(3)) === 51"));
    CHECK(holds("through(meant, item, [item, , 3]) === '1,1,,3' && through(meant, item, Object.assign([item], { length: 3 })) === '1,1,,' && through(meant, item, { length: 1, 0: item }) === '1,1,,'"));
    CHECK(holds("through(meant, item, Object.defineProperty([item, 2], 1, { get: () => 7 })) === '1,1,7,' && through(meant, item, null) === '1,,,' && through(Math.max, null, [1, 5]) === 5 && through(counted, null, [1, 5]) === 2 && through(rested, null, Object.assign([1], { length: 3 })) === 3"));
    for (int i = 0; i < countof(held); i++)
        CHECK(JS_REF_COUNT(held[i]) == counts[i]);
    CHECK(holds("(() => { empties = true; list = [{ id: 'only here' }, 2]; const seen = through(meant, item, list) + list.join(); empties = false; return seen === '1,only here,2,new'; })()"));
    CHECK(holds("[[null, []], [class { constructor() {} }, []], [meant, 5]].map(([f, l]) => { try { through(f, item, l); } catch (e) { return e.name; } }).join() === 'TypeError,TypeError,TypeError'"));
    CHECK(holds("(() => { Function.prototype.apply = function () { return 'struck'; }; try { return through(meant, item, list) === 'struck'; } finally { Function.prototype.apply = saved; } })()"));
    js("for (const name of ['count', 'item', 'list', 'empties', 'saved', 'meant', 'all', 'counted', 'rested', 'through']) delete globalThis[name]; undefined");
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
    j2_is_on = was_on;
#endif
}

/// What a caller has borrowed or read stays right while a function runs that lets go of it or changes it (`borrow.js`), with everything compiled after two runs as well.
static void nobody_loses_what_is_borrowed(void)
{
    same_with_each_setting(borrowed_values, "borrow.js", 0, 0);
#if J2_IS_BUILT
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    j2_is_on = true;
    j2_runs_before = 2;
    second_after(2);
    char *seen = seen_by(1, borrowed_values, "borrow.js", JS_EVAL_TYPE_GLOBAL, 0, 0);
    const bool is_right = seen && !strncmp(seen, "nobody loses", 12);
    CHECK(is_right);
    if (!is_right)
        printf("     %.300s\n", seen ? seen : "nothing");
    free(seen);
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
    j2_is_on = was_on;
    translate_after(1);
#endif
}

/// Each turn of a loop and each call takes one from the counter of interrupts. With an odd number of calls in a turn the counter is at its end at a call each time, and never at the end of a
/// turn, where a loop gets its code. Inside of a loop that takes one as well it moves by a few steps only.
static void a_loop_with_calls_gets_code_of_its_own(void)
{
#if J2_IS_BUILT
    static const char *const bodies[] = {
        "t = (t * 31 + 'ab'.charCodeAt(i & 1)) & 65535;",
        "t = ('ab'.charCodeAt(i & 1) + 'ab'.charCodeAt(t & 1) + 'ab'.charCodeAt(i & 1)) & 65535;",
        "for (let k = 0; k < 1000; k++) t = (t + 'ab'.charCodeAt(k & 1)) & 65535;",
    };
    static const int turns[] = { 200000, 100000, 200 };
    const bool was_on = j2_is_on;
    const uint32_t runs = j2_runs_before;
    j2_is_on = true;
    j2_runs_before = 1 << 30;
    translate_after(1);
    for (size_t i = 0; i < 2 * countof(bodies); i++) {
        char source[512];
        snprintf(source, sizeof(source), "globalThis.long = n => { let t = 1; for (let i = 0; i < n; i++) { %s } return t; }; long(2); undefined", bodies[i / 2]);
        js(source);
        snprintf(source, sizeof(source), "long(%d) >= 0", turns[i / 2]);
        ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT - i % 2;
        CHECK(holds(source));
        const T2Code *code = bytecode_of("long")->t2;
        CHECK(code && code->past && code->past->rounds);
    }
    js("delete globalThis.long; undefined");
    j2_runs_before = runs;
    j2_is_on = was_on;
#endif
}

/// Generated programs have functions with thousands of variables and conditions. The second compiler refuses what would take more memory or time than one compile may, for good, and
/// the first JIT goes on. A usual one is compiled.
static void one_compile_has_a_limit(void)
{
#if J2_IS_BUILT
    static const struct { int vars, loops, conditions; bool is_too_large; } sizes[] = { { 40, 2, 20, false }, { 300, 6, 100, true }, { 3700, 6, 100, true }, { 3700, 1, 60, true }, { 60, 3, 60, false } };
    const uint32_t runs = j2_runs_before;
    j2_runs_before = 2;
    second_after(2);
    translate_after(1);
    for (size_t i = 0; i < countof(sizes); i++) {
        double alone, both;
        bool has_code, is_given_up;
        const size_t before = bytes_for(sizes[i].vars, sizes[i].loops, sizes[i].conditions, false, &alone, &has_code, &is_given_up);
        const size_t with = bytes_for(sizes[i].vars, sizes[i].loops, sizes[i].conditions, true, &both, &has_code, &is_given_up);
        CHECK(alone == both);
        CHECK(with < before + J2_MOST_MEMORY + (4 << 20));
        CHECK(is_given_up == sizes[i].is_too_large && has_code == !sizes[i].is_too_large);
        if (is_given_up != sizes[i].is_too_large || with >= before + J2_MOST_MEMORY + (4 << 20))
            printf("     %d variables, %d loops, %d conditions: %zu KB more, code %d, given up %d\n", sizes[i].vars, sizes[i].loops, sizes[i].conditions, (with - before) >> 10, has_code, is_given_up);
    }
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
#endif
}

/// A return lets go of every variable. Nothing survives it, so it must not look through all others for each of them. And who has borrowed a value from another variable
/// must not get its count behind everybody else: a block would be lost with each call.
static void a_return_looks_at_each_variable_once(void)
{
#if J2_IS_BUILT && defined(J2_ASKS)
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    j2_is_on = true;
    j2_runs_before = 2;
    second_after(2);
    translate_after(1);
    js("globalThis.many = new Function('x', `var ${Array.from({ length: 1000 }, (_, i) => 'v' + i)}; ${Array.from({ length: 120 }, (_, i) => `if (x === ${i + 100}) return ${i};`).join(' ')} return x;`);"
       "globalThis.heir = o => { let a = null, b = { v: o }; a = b; if (o === 5) return a.v; return b.v; }; undefined");
    const uint64_t before = j2_looks;
    CHECK(holds("Array.from({ length: 12 }, (_, i) => many(i)).join() === '0,1,2,3,4,5,6,7,8,9,10,11' && many(219) === 119"));
    const JSFunctionBytecode *b = bytecode_of("many");
    const T2Code *code = b->second ? b->second->t2 : b->t2;
    CHECK(code && code->j2);
    CHECK(j2_looks > before && j2_looks - before <= J2_MOST_WORK);
    if (j2_looks - before > J2_MOST_WORK)
        printf("     looked at %.1f million places\n", (double)(j2_looks - before) / 1e6);
    int64_t blocks[2];
    for (int k = 0; k < 2; k++) {
        JSMemoryUsage usage;
        js("for (let i = 0; i < 200; i++) heir(i); undefined");
        JS_RunGC(rt);
        JS_ComputeMemoryUsage(rt, &usage);
        blocks[k] = usage.malloc_count;
    }
    b = bytecode_of("heir");
    code = b->second ? b->second->t2 : b->t2;
    CHECK(code && code->j2);
    CHECK(blocks[1] < blocks[0] + 100);
    js("delete globalThis.many; delete globalThis.heir; undefined");
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
    j2_is_on = was_on;
#endif
}

/// While a function is left, an iterator gets its `return` called, and other pieces of a script can run too. What stood in place of a call is gone by then, with the function object
/// that a stack or a CallSite would show. The interpreter says what is right.
static void who_has_gone_is_not_found(void)
{
    static const uint32_t settings[] = { 1, 2, 7 };
    char *right = seen_by(NEVER, unwound, "unwound.js", JS_EVAL_TYPE_MODULE, 0, 0);
    CHECK(right && strstr(right, "destructuring") && !strstr(right, "changes at"));
    second_after(2);
    for (size_t i = 0; i < countof(settings); i++) {
        char *seen = seen_by(settings[i], unwound, "unwound.js", JS_EVAL_TYPE_MODULE, 0, 0);
        CHECK(right && seen && !strcmp(seen, right));
        if (right && seen && strcmp(seen, right))
            printf("     right:\n%s\n     translated after %u calls:\n%s\n", right, settings[i], seen);
        free(seen);
    }
    second_after(T2_RUNS_BEFORE);
    translate_after(1);
    free(right);
}

static void nothing_is_wrong_with_texts_that_grow(void)
{
    says_with_each_setting(grown, "grown.js", "nothing is wrong with texts that grow");
}

/// Without memory for more room an append throws, or it finds just enough. The text is the old one or the new one, and the next append goes on with it.
static void a_text_grows_or_stays(void)
{
    static const char *const starts[] = { "'0123456789'.repeat(40)", "'0123456789'.repeat(600) + 'x'.repeat(3000) + 'y'.repeat(500)" };
    js("globalThis.append = null; globalThis.read = null; undefined");
    for (int i = 0; i < countof(starts); i++) {
        char source[300];
        snprintf(source, sizeof(source), "new Function(`let g = %s; read = () => g; append = () => { g += 'abc'; };`)(); globalThis.wanted = read(); undefined", starts[i]);
        js(source);
        JSValueConst append = lk_decode(js("append"));
        int refused = 0;
        for (int room = 0; room < 14000; room += 16) {
            JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
            JSValue value = JS_Call(ctx, append, JS_UNDEFINED, 0, NULL);
            JS_SetMemoryLimit(rt, 0);
            const bool is_refused = JS_IsException(value);
            if (is_refused)
                JS_FreeValue(ctx, JS_GetException(ctx));
            refused += is_refused;
            JS_FreeValue(ctx, value);
            if (!is_refused)
                js("wanted = [wanted, 'abc'].join(''); undefined");
            if (room % 256 == 0 || is_refused)
                CHECK(holds("read() === wanted && read().length === wanted.length"));
        }
        CHECK(refused > 0);
    }
    js("for (const name of ['append', 'read', 'wanted']) delete globalThis[name]; undefined");
}

/// How many of 400 appends to the text of a captured variable gave it another address, and whether the text is right at the end. `kind` is a function that appends.
static int moves_of_a_text(const char *kind, const char *start)
{
    char source[600];
    snprintf(source, sizeof(source), "globalThis.append = null; globalThis.read = null; new Function(`let g = %s, h = ''; read = () => g; append = %s;`)(); globalThis.wanted = read(); globalThis.piece = 'abc'.slice(0); undefined", start, kind);
    js(source);
    int moves = 0;
    const void *piece = JS_VALUE_GET_PTR(lk_decode(js("piece")));
    const int holders = JS_REF_COUNT(piece);
    const void *last = NULL;
    const JSValue *text = JS_VALUE_GET_OBJ(lk_decode(js("read")))->u.func.var_refs[0]->pvalue;
    for (int i = 0; i < 400; i++) {
        js("append(piece); undefined");
        moves += JS_VALUE_GET_PTR(*text) != last;
        last = JS_VALUE_GET_PTR(*text);
    }
    CHECK(JS_REF_COUNT(piece) == holders);
    CHECK(holds("read() === wanted + 'abc'.repeat(400) && read().length === wanted.length + 1200"));
    return moves;
}

/// The text of a captured variable grows where it lies, in the interpreter and in both kinds of machine code. If somebody else holds it, that text stays as it was.
static void a_captured_text_grows(void)
{
    static const char *const grow[] = {
        "a => { g += a; }", "a => { g = g + a; }", "a => (g += a).length", "a => { if (a !== null) g += a; }", "a => { g += h + a; }", "function (a) { for (let i = 0; i < 1; i++) g += a; }",
    };
    static const char *const held[] = { "a => { h = g; g += a; }", "a => [g, g += a].length", "a => { const old = g; g += a; return old; }", "a => ((x, y) => x)(g, g += a)" };
#if J2_IS_BUILT
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    j2_runs_before = 2;
#endif
    for (int setting = 0; setting < 2 + J2_IS_BUILT; setting++) {
        translate_after(setting ? 1 : NEVER);
#if J2_IS_BUILT
        j2_is_on = setting == 2;
        second_after(setting == 2 ? 2 : T2_RUNS_BEFORE);
#endif
        for (int i = 0; i < countof(grow); i++) {
            const int moves = moves_of_a_text(grow[i], "'0123456789'.repeat(4)"), wide = moves_of_a_text(grow[i], "'\\u20ac'.repeat(40)"), rope = moves_of_a_text(grow[i], "'0123456789'.repeat(600) + 'x'.repeat(3000)");
            CHECK(moves <= 20 && rope <= 12);
            if (moves > 20 || rope > 12)
                printf("     setting %d, %s: a flat text moved %d times, a rope %d, a wide text %d\n", setting, grow[i], moves, rope, wide);
        }
        for (int i = 0; i < countof(held); i++)
            CHECK(moves_of_a_text(held[i], "'0123456789'.repeat(4)") == 400);
        CHECK(holds("(() => { let g = 'x'.repeat(100), kept = []; const add = a => { g += a; }; for (let i = 0; i < 60; i++) { if (i % 3 === 0) kept.push(g); add('ab'); } return kept.every((t, k) => t === 'x'.repeat(100) + 'ab'.repeat(3 * k)); })()"));
    }
#if J2_IS_BUILT
    j2_is_on = was_on;
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
#endif
    translate_after(1);
    js("for (const name of ['append', 'read', 'wanted', 'piece']) delete globalThis[name]; undefined");
}

/// With the interpreter, with the first JIT and with the second compiler, which makes no list of the names.
static void every_walk_finds_its_names(void)
{
#if J2_IS_BUILT
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    j2_runs_before = 2;
#endif
    for (int setting = 0; setting < 1 + J2_IS_BUILT; setting++) {
#if J2_IS_BUILT
        j2_is_on = setting;
        second_after(setting ? 2 : T2_RUNS_BEFORE);
#endif
        says_with_each_setting(walked, "walked.js", "every walk finds its names");
        same_with_each_setting(random_walks, "walks.js", 1 + setting * PROGRAMS, PROGRAMS);
    }
#if J2_IS_BUILT
    j2_is_on = was_on;
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
#endif
    translate_after(1);
}

/// Without memory for its object a walk throws and leaves nothing behind, or it finds every name. A collection in front of each try takes the objects that wait for the next walk.
static void a_walk_finds_no_memory(void)
{
#if J2_IS_BUILT
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    j2_runs_before = 2;
    j2_is_on = true;
    second_after(2);
#endif
    js("globalThis.steps = [0]; globalThis.walks = (o, steps) => { let n = 0; for (const k in o) for (const m in o) { n += o[k] * o[m]; steps[0]++; } return n; }; globalThis.walked = { a: 1, b: 2, c: 3 }; for (let i = 0; i < 40; i++) walks(walked, steps); undefined");
    JSValueConst walks = lk_decode(js("walks")), args[] = { lk_decode(js("walked")), lk_decode(js("steps")) };
    int refused = 0, done = 0;
    for (int room = 0; room < 1500; room += 8) {
        JS_RunGC(rt);
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
        JSValue value = JS_Call(ctx, walks, JS_UNDEFINED, 2, args);
        JS_SetMemoryLimit(rt, 0);
        if (JS_IsException(value)) {
            refused++;
            JS_FreeValue(ctx, JS_GetException(ctx));
        } else {
            done++;
            CHECK(JS_VALUE_GET_TAG(value) == JS_TAG_INT && JS_VALUE_GET_INT(value) == 36);
        }
        CHECK(!JS_HasException(ctx));
    }
    CHECK(refused > 0 && done > 0);
    CHECK(holds("walks(walked, steps) === 36"));
#if J2_IS_BUILT
    j2_is_on = was_on;
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
#endif
    js("for (const name of ['steps', 'walks', 'walked']) delete globalThis[name]; undefined");
}

/// A walk holds its object and the layout with which it began, and lets go of both however it ends. `Object.keys(value).length` takes over nothing.
static void a_walk_that_ends_holds_nothing(void)
{
#if J2_IS_BUILT
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    j2_runs_before = 2;
    j2_is_on = true;
    second_after(2);
#endif
    js("globalThis.leave = (o, how) => { for (const k in o) for (const m in o) { if (how === 1) break; if (how === 2) return k + m; if (how === 3) throw k; if (how === 4) for (const n in o) if (n === m) throw o[n]; } return how; };"
       "globalThis.counts = o => Object.keys(o).length; globalThis.stays = { a: 1, b: 2 };"
       "globalThis.rounds = name => { for (let i = 0; i < 400; i++) { const o = i % 2 ? { a: 1, b: 2, c: i } : { ['n' + name + i]: i, b: 2 }; try { leave(o, i % 5); } catch {} counts(o); } }; rounds('first'); undefined");
    JSObject *stays = JS_VALUE_GET_OBJ(lk_decode(js("stays")));
    int holders = 0, objects = 0, layouts = 0;
    for (int round = 0; round < 3; round++) {
        js("rounds(Math.random()); for (let i = 0; i < 100; i++) { try { leave(stays, i % 5); } catch {} counts(stays); } undefined");
        JS_RunGC(rt);
        JSMemoryUsage usage;
        JS_ComputeMemoryUsage(rt, &usage);
        if (round) {
            CHECK(JS_REF_COUNT(stays) == holders);
            CHECK(usage.obj_count <= objects + 5);
            CHECK(rt->shape_hash_count <= layouts + 20);
        }
        holders = JS_REF_COUNT(stays), objects = usage.obj_count, layouts = rt->shape_hash_count;
    }
#if J2_IS_BUILT
    j2_is_on = was_on;
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
#endif
    js("for (const name of ['leave', 'counts', 'stays', 'rounds']) delete globalThis[name]; undefined");
}

static void nothing_is_wrong_with_elements_that_grow(void)
{
    says_with_each_setting(grown_elements, "grown-elements.js", "nothing is wrong with elements that grow");
}

/// How many of 400 calls gave the text that `read` finds another address, and whether the text is right at the end. `kind` is a function that appends its argument to `l[0]` and `o.t`.
static int moves_of_an_element(const char *kind, const char *start, const char *read)
{
    char source[900];
    snprintf(source, sizeof(source), "new Function(`let l = [%s, 'x'], o = { n: 1, t: %s, own: 1 }, h = '', i = 0, name = Object.keys(o)[1]; read = () => %s; append = %s;`)(); globalThis.wanted = read(); globalThis.piece = 'abc'.slice(0); undefined", start, start, read, kind);
    js("globalThis.append = null; globalThis.read = null; undefined");
    js(source);
    int moves = 0;
    const void *piece = JS_VALUE_GET_PTR(lk_decode(js("piece"))), *last = NULL;
    const int holders = JS_REF_COUNT(piece);
    JSValueConst reader = lk_decode(js("read"));
    for (int i = 0; i < 400; i++) {
        js("append(piece); undefined");
        JSValue text = JS_Call(ctx, reader, JS_UNDEFINED, 0, NULL);
        moves += JS_VALUE_GET_PTR(text) != last;
        last = JS_VALUE_GET_PTR(text);
        JS_FreeValue(ctx, text);
    }
    CHECK(JS_REF_COUNT(piece) == holders);
    CHECK(holds("read() === wanted + 'abc'.repeat(400) && read().length === wanted.length + 1200"));
    return moves;
}

/// The text of an element or a property grows where it lies, in the interpreter and in both kinds of machine code. If somebody else holds it, that text stays as it was.
static void a_text_in_an_object_grows(void)
{
    static const struct { const char *kind, *read; } grow[] = {
        { "a => { l[0] += a; }", "l[0]" }, { "a => { l[i] += a; }", "l[0]" }, { "a => { l[0] = l[0] + a; }", "l[0]" }, { "a => (l[0] += a).length", "l[0]" }, { "(a, m = l) => { m[0] += a; }", "l[0]" },
        { "a => { o.t += a; }", "o.t" }, { "a => { o.t = o.t + a; }", "o.t" }, { "a => (o.t += a).length", "o.t" }, { "a => { o[name] += a; }", "o.t" }, { "function (a) { for (let i = 0; i < 1; i++) o.t += h + a; }", "o.t" },
        { "a => { const p = o; if (a !== null) p.t += a; }", "o.t" }, { "function (a) { return (function () { this.t += a; }).call(o); }", "o.t" }, { "a => { const add = (m, x) => { m[0] += x; }; add(l, a); }", "l[0]" },
    };
    static const struct { const char *kind, *read; } held[] = {
        { "a => { h = l[0]; l[0] += a; }", "l[0]" }, { "a => { h = o.t; o.t += a; }", "o.t" }, { "a => [l[0], l[0] += a].length", "l[0]" }, { "a => { l[1] = l[0]; l[0] += a; }", "l[0]" }, { "a => ((x, y) => x)(o.t, o.t += a)", "o.t" }, { "a => { l[1] = o.t; o.t += a; }", "o.t" },
    };
#if J2_IS_BUILT
    const uint32_t runs = j2_runs_before;
    const bool was_on = j2_is_on;
    j2_runs_before = 2;
#endif
    for (int setting = 0; setting < 2 + J2_IS_BUILT; setting++) {
        translate_after(setting ? 1 : NEVER);
#if J2_IS_BUILT
        j2_is_on = setting == 2;
        second_after(setting == 2 ? 2 : T2_RUNS_BEFORE);
#endif
        for (int i = 0; i < countof(grow); i++) {
            const int moves = moves_of_an_element(grow[i].kind, "'0123456789'.repeat(4)", grow[i].read), rope = moves_of_an_element(grow[i].kind, "'0123456789'.repeat(600) + 'x'.repeat(3000)", grow[i].read);
            CHECK(moves <= 45 && rope <= 12);
            if (moves > 45 || rope > 12)
                printf("     setting %d, %s: a flat text moved %d times, a rope %d\n", setting, grow[i].kind, moves, rope);
        }
        for (int i = 0; i < countof(held); i++)
            CHECK(moves_of_an_element(held[i].kind, "'0123456789'.repeat(4)", held[i].read) == 400);
    }
#if J2_IS_BUILT
    j2_is_on = was_on;
    j2_runs_before = runs;
    second_after(T2_RUNS_BEFORE);
#endif
    translate_after(1);
    js("for (const name of ['append', 'read', 'wanted', 'piece']) delete globalThis[name]; undefined");
}

RUN_TESTS(
    { "a text in an object grows", a_text_in_an_object_grows },
    { "nothing is wrong with elements that grow", nothing_is_wrong_with_elements_that_grow },
    { "a walk that ends holds nothing", a_walk_that_ends_holds_nothing },
    { "every walk finds its names", every_walk_finds_its_names },
    { "a walk finds no memory", a_walk_finds_no_memory },
    { "a captured text grows", a_captured_text_grows },
    { "nothing is wrong with texts that grow", nothing_is_wrong_with_texts_that_grow },
    { "a text grows or stays", a_text_grows_or_stays },
    { "a table that grows loses nothing", a_table_that_grows_loses_nothing },
    { "a table grows only for who needs it", a_table_grows_only_for_who_needs_it },
    { "every loop can be stopped", every_loop_can_be_stopped },
    { "a loop is translated while it runs", a_loop_is_translated_while_it_runs },
    { "a frame says which code it runs", a_frame_says_which_code_it_runs },
    { "a function is judged once", a_function_is_judged_once },
    { "a function stands in place of its call", a_function_stands_in_place_of_its_call },
    { "a function of the runtime stands in no script", a_function_of_the_runtime_stands_in_no_script },
    { "the script that runs is that of the function", the_script_that_runs_is_that_of_the_function },
    { "a watched run needs no more of the stack", a_watched_run_needs_no_more_of_the_stack },
    { "a watched run gives the counter back", a_watched_run_gives_the_counter_back },
    { "second listings have one purse", second_listings_have_one_purse },
    { "loops leave room for others", loops_leave_room_for_others },
    { "functions stand inside of each other", functions_stand_inside_of_each_other },
    { "calls in an async function go in", calls_in_an_async_function_go_in },
    { "an unborn variable belongs to its realm", an_unborn_variable_belongs_to_its_realm },
    { "nothing is wrong in place of a call", nothing_is_wrong_in_place_of_a_call },
    { "functions become these operations", functions_become_these_operations },
    { "notes say what came by", notes_say_what_came_by },
    { "one compile has a limit", one_compile_has_a_limit },
    { "a return looks at each variable once", a_return_looks_at_each_variable_once },
    { "a constant fills its place again", a_constant_fills_its_place_again },
    { "a stop leaves no frame", a_stop_leaves_no_frame },
    { "functions and loops are translated", functions_and_loops_are_translated },
    { "code goes with the last function", code_goes_with_the_last_function },
    { "one region is large", one_region_is_large },
    { "no room for one is no reason for all", no_room_for_one_is_no_reason_for_all },
    { "code out of reach calls the same functions", code_out_of_reach_calls_the_same_functions },
    { "only the files of a system know it", only_the_files_of_a_system_know_it },
#ifdef __APPLE__
    { "new code is asked for", new_code_is_asked_for },
#endif
#ifdef __linux__
    { "without new code", without_new_code },
#endif
    { "nothing is wrong in the corners", nothing_is_wrong_in_the_corners },
    { "nothing is wrong with the literals", nothing_is_wrong_with_the_literals },
    { "nothing is wrong with the properties", nothing_is_wrong_with_the_properties },
    { "nothing is wrong in the loops", nothing_is_wrong_in_the_loops },
    { "a loop that is called once leaves the interpreter", a_loop_that_is_called_once_leaves_the_interpreter },
    { "closures see the variables of Bun", closures_see_the_variables_of_bun },
    { "a symbol is not its text", a_symbol_is_not_its_text },
    { "no condition goes wrong", no_condition_goes_wrong },
    { "what is lent stays", what_is_lent_stays },
    { "every element is right", every_element_is_right },
    { "every bit is right", every_bit_is_right },
    { "the engine answers directly", the_engine_answers_directly },
    { "a borrowed question is answered", a_borrowed_question_is_answered },
    { "call and apply are not in the stack", call_and_apply_are_not_in_the_stack },
    { "a call goes straight", a_call_goes_straight },
    { "a list is handed on", a_list_is_handed_on },
    { "nobody loses what is borrowed", nobody_loses_what_is_borrowed },
    { "a loop with calls gets code of its own", a_loop_with_calls_gets_code_of_its_own },
    { "a live binding is read each time", a_live_binding_is_read_each_time },
    { "variables hold what they get", variables_hold_what_they_get },
    { "a return leaves a try", a_return_leaves_a_try },
    { "a join finds no memory", a_join_finds_no_memory },
    { "the machine code asks the table", the_machine_code_asks_the_table },
    { "a literal is born with its values", a_literal_is_born_with_its_values },
    { "a literal is born with its shape", a_literal_is_born_with_its_shape },
    { "a full table learns a copy", a_full_table_learns_a_copy },
    { "a class earns its room", a_class_earns_its_room },
    { "a bound function is made when somebody asks", a_bound_function_is_made_when_somebody_asks },
    { "a method that is asked for is bound at once", a_method_that_is_asked_for_is_bound_at_once },
    { "a method whose steps are never known is bound at once", a_method_whose_steps_are_never_known_is_bound_at_once },
    { "a new property may hide one of the prototype", a_new_property_may_hide_one_of_the_prototype },
    { "what hides a name is not remembered at any price", what_hides_a_name_is_not_remembered_at_any_price },
    { "the programs of every run", the_programs_of_every_run },
    { "a module is linked in a watched run", a_module_is_linked_in_a_watched_run },
    { "programs that no run had before", programs_that_no_run_had_before },
    { "who has gone is not found", who_has_gone_is_not_found })

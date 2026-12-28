#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void setup(void)
{
    static bool done;
    if (done)
        return;
    done = true;
    js("globalThis.show = () => JSON.stringify([RegExp.input, RegExp.lastMatch, RegExp.lastParen, RegExp.leftContext, RegExp.rightContext, RegExp.$1, RegExp.$2]);"
       "globalThis.is = (...expected) => show() === JSON.stringify(expected) || (globalThis.seen = show(), false);"
       "globalThis.textOf = f => { try { f() } catch (error) { return `${error.constructor.name}: ${error.message}` } return 'nothing' };");
}

static void is_empty_before_the_first_match(void)
{
    setup();
    CHECK(holds("is('', '', '', '', '', '', '') && RegExp.$9 === '' && RegExp.multiline === false"));
}

static void counts_more_groups_than_a_byte_holds(void)
{
    setup();
    js("globalThis.groups = (count, open, flags) => new RegExp(Array.from({ length: count }, (_, i) => `${open(i)}w${i};)`).join('|'), flags)");
    CHECK(holds("(m => m.length === 301 && m[300] === 'w299;' && m[299] === undefined && m.groups.g299 === 'w299;')"
                "(groups(300, i => `(?<g${i}>`, '').exec('w299;'))"));
    CHECK(holds("new RegExp('(a)'.repeat(300) + '\\\\300').exec('a'.repeat(301)).length === 301"));
    CHECK(holds("new RegExp('(a)'.repeat(300) + '\\\\300').exec('a'.repeat(300)) === null"));
    CHECK(holds("(m => m.length === 16001 && m[16000] === 'w15999;' && m[1] === undefined)"
                "(new RegExp(`(?:${groups(16000, () => '(', '').source})+x`).exec('w0;w15999;x'))"));
    CHECK(holds("/(?:(?<y>\\d{4})-|(?<y>x))\\k<y>/.exec('2020-2020')[0] === '2020-2020'"));
    CHECK(holds("'aBAb'.replace(/(b)(a)/gi, '$2$1') === 'aABb' && 'x-y'.split(/(-)/).join() === 'x,-,y'"));
    CHECK(holds("/(?:(a)|b)*/.exec('ab').join() === 'ab,' && /(?<=(\\d))x\\1/.exec('1x1').index === 1"));
    CHECK(holds("textOf(() => new RegExp('()'.repeat(70000))).startsWith('SyntaxError')"));
}

static void shows_the_last_successful_match(void)
{
    setup();
    CHECK(holds("/b(c)(d)?/.exec('abce') && is('abce', 'bc', '', 'a', 'e', 'c', '')"));
    CHECK(holds("!/zz/.test('abc') && is('abce', 'bc', '', 'a', 'e', 'c', '')"));
    CHECK(holds("/(x)(y)/.test('wxyz') && is('wxyz', 'xy', 'y', 'w', 'z', 'x', 'y')"));
    CHECK(holds("RegExp.$_ === 'wxyz' && RegExp['$&'] === 'xy' && RegExp['$+'] === 'y' && RegExp['$`'] === 'w' && RegExp[\"$'\"] === 'z'"));
    CHECK(holds("/(1)(2)(3)(4)(5)(6)(7)(8)(9)(0)/.test('1234567890') && RegExp.$9 === '9' && RegExp.lastParen === '0'"));
    CHECK(holds("/(é)☃/.test('aé☃b') && is('aé☃b', 'é☃', 'é', 'a', 'b', 'é', '')"));
    CHECK(holds("/(?<=a)(é)/u.test('aé') && is('aé', 'é', 'é', 'a', '', 'é', '')"));
    CHECK(holds("(() => { const sticky = /(k)/y; sticky.lastIndex = 1; return sticky.test('akk') })() && is('akk', 'k', 'k', 'a', 'k', 'k', '')"));
    CHECK(holds("(() => { const sticky = /(z)/y; sticky.lastIndex = 5; return sticky.test('z') })() === false && RegExp.input === 'akk'"));
    CHECK(holds("(() => { const long = 'x'.repeat(3000) + 'q' + 'y'.repeat(3000); /(q)/.test(long); return RegExp.leftContext.length === 3000 && RegExp.rightContext.length === 3000 && RegExp.input === long })()"));
}

static void follows_the_string_methods(void)
{
    setup();
    CHECK(holds("'hello world'.replace(/o(.)/g, 'x') && is('hello world', 'or', 'r', 'hello w', 'ld', 'r', '')"));
    CHECK(holds("'hello'.replace('h', 'x') && RegExp.lastMatch === 'or'"));
    CHECK(holds("'a1b2'.replace(/(\\d)/g, '') === 'ab' && is('a1b2', '2', '2', 'a1b', '', '2', '')"));
    CHECK(holds("'a1b2'.replace(/(\\d)/, '') === 'ab2' && is('a1b2', '1', '1', 'a', 'b2', '1', '')"));
    CHECK(holds("'a1b2'.split(/(\\d)/) && RegExp.lastMatch === '2' && RegExp.leftContext === 'a1b'"));
    CHECK(holds("'a1b2'.match(/\\d/g) && RegExp.lastMatch === '2' && RegExp.leftContext === 'a1b'"));
    CHECK(holds("'a1b2'.search(/b/) === 2 && RegExp.lastMatch === 'b' && RegExp.rightContext === '2'"));
    CHECK(holds("'aaa'.matchAll(/(a)/g).next() && RegExp.leftContext === '' && RegExp.rightContext === 'aa'"));
    CHECK(holds("(() => { const seen = []; 'xyz'.replace(/(x)|(y)|(z)/g, () => { seen.push(RegExp.lastMatch + RegExp.leftContext); /other/.test('other'); return '' }); return seen.join() })() === 'x,yx,zxy'"));
    CHECK(holds("(() => { const seen = []; 'ab'.replace(/(a)|(b)/g, () => { const re = /(a)|(b)/g; seen.push(RegExp.lastMatch); return '' }); return seen.join() })() === 'a,b'"));
    CHECK(holds("(() => { const own = /a/g; own.test('ab'); let left = 1; own.exec = () => left-- ? Object.assign(['b'], { index: 1 }) : null;"
                " let seen; 'ab'.replace(own, () => { seen = RegExp.lastMatch; return '' }); return seen })() === 'a'"));
    CHECK(holds("(() => { const seen = []; 'ab'.replace(/(?<one>a)|(b)/dg, () => { seen.push(RegExp.lastMatch); return '' }); return seen.join() })() === 'a,b'"));
}

static void input_and_multiline_can_be_assigned(void)
{
    setup();
    CHECK(holds("/(q)/.test('q') && (RegExp.input = 5, is('5', 'q', 'q', '', '', 'q', ''))"));
    CHECK(holds("(RegExp.$_ = 'other', RegExp.input) === 'other' && /(w)/.test('w') && RegExp.input === 'w'"));
    CHECK(holds("(RegExp.multiline = 1, RegExp.multiline === true && RegExp['$*'] === true) && (RegExp['$*'] = '', RegExp.multiline === false)"));
    CHECK(holds("textOf(() => { 'use strict'; RegExp.$1 = 'no' }).startsWith('TypeError: ') && RegExp.$1 === 'w'"));
}

static void has_the_shape_of_bun(void)
{
    setup();
    CHECK(holds("['input', '$_', 'multiline', '$*', 'lastMatch', '$&', 'lastParen', '$+', 'leftContext', '$`', 'rightContext', \"$'\", '$1', '$9'].every(key => {"
                " const d = Object.getOwnPropertyDescriptor(RegExp, key); return d && !d.enumerable && d.configurable && d.get.name === 'get ' + key })"));
    CHECK(holds("textOf(() => (class Own extends RegExp {}).$1) === 'TypeError: RegExp.$N getters require RegExp constructor as |this|'"));
    CHECK(holds("textOf(() => Object.getOwnPropertyDescriptor(RegExp, 'input').get.call({})) === 'TypeError: RegExp.input getter requires RegExp constructor as |this|'"));
    CHECK(holds("textOf(() => Object.getOwnPropertyDescriptor(RegExp, 'lastMatch').get.call({})) === 'TypeError: RegExp.lastMatch getter require RegExp constructor as |this|'"));
    CHECK(holds("textOf(() => Object.getOwnPropertyDescriptor(RegExp, 'multiline').set.call({}, 1)) === 'TypeError: RegExp.multiline setters require RegExp constructor as |this|'"));
    CHECK(holds("(new (class extends RegExp {})('(s)')).test('s') && RegExp.$1 === 's'"));
}

static void each_realm_has_its_own(void)
{
    setup();
    JSContext *other = lk_context_create(rt, lk_context(ctx)->bun_vm);
    js("/(mine)/.test('mine')");
    JSValue theirs = JS_Eval(other, "/(theirs)/.test('theirs'); RegExp.$1", 36, "other.js", JS_EVAL_TYPE_GLOBAL);
    const char *text = JS_ToCString(other, theirs);
    CHECK(text && !strcmp(text, "theirs"));
    JS_FreeCString(other, text);
    JS_FreeValue(other, theirs);
    CHECK(holds("RegExp.$1 === 'mine'"));
    lk_context_destroy(other);
    collect();
}

/// `--sealed` leaves `RegExp` out of a program that does not name it, and the program can still come to `match` by a name that
/// it makes at run time.
static void a_realm_without_the_class_throws(void)
{
    JSContext *bare = JS_NewContextRaw(rt);
    CHECK(!JS_AddIntrinsicBaseObjects(bare) && !JS_AddIntrinsicEval(bare));
    static const char *const calls[] = { "'abc'.match('b')", "'abc'.matchAll('b')", "'abc'.search('b')", "'abc'.match()" };
    static const char text[] = "try { %s; 'nothing' } catch (e) { e instanceof TypeError && e.message.startsWith('RegExp was left out') && e.message.endsWith('--keep=g:RegExp') }";
    for (size_t i = 0; i < countof(calls); i++) {
        char program[512];
        snprintf(program, sizeof(program), text, calls[i]);
        JSValue answer = JS_Eval(bare, program, strlen(program), "bare.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_VALUE_GET_TAG(answer) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(answer));
        JS_FreeValue(bare, answer);
    }
    static const char own[] = "'abc'.match({ [Symbol.match]: text => text + '!' }) + 'aba'.split('b').length + 'aba'.replace('b', 'c')";
    JSValue answer = JS_Eval(bare, own, sizeof(own) - 1, "bare.js", JS_EVAL_TYPE_GLOBAL);
    const char *characters = JS_ToCString(bare, answer);
    CHECK(characters && !strcmp(characters, "abc!2aca"));
    JS_FreeCString(bare, characters);
    JS_FreeValue(bare, answer);
    JS_FreeContext(bare);
}

RUN_TESTS(
    { "is empty before the first match", is_empty_before_the_first_match },
    { "counts more groups than a byte holds", counts_more_groups_than_a_byte_holds },
    { "shows the last successful match", shows_the_last_successful_match },
    { "follows the string methods", follows_the_string_methods },
    { "input and multiline can be assigned", input_and_multiline_can_be_assigned },
    { "has the shape of bun", has_the_shape_of_bun },
    { "each realm has its own", each_realm_has_its_own },
    { "a realm without the class throws", a_realm_without_the_class_throws })

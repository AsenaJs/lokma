#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void prepare(void)
{
    js("globalThis.withValue = { anchor: ['a', 'name'], fontcolor: ['font', 'color'], fontsize: ['font', 'size'], link: ['a', 'href'] };"
       "globalThis.without = { big: 'big', blink: 'blink', bold: 'b', fixed: 'tt', italics: 'i', small: 'small', strike: 'strike', sub: 'sub', sup: 'sup' };"
       "globalThis.each = f => Object.entries(withValue).every(([name, [tag, attribute]]) => f(name, text => `<${tag} ${attribute}=\"${text}\">a</${tag}>`));"
       "globalThis.nameOf = f => { try { f() } catch (error) { return error.name } };"
       "undefined");
}

static void a_missing_value_is_a_text(void)
{
    CHECK(holds("'a'.link(null) === '<a href=\"null\">a</a>'"));
    CHECK(holds("each((name, html) => 'a'[name](null) === html('null'))"));
    CHECK(holds("each((name, html) => 'a'[name]() === html('undefined'))"));
    CHECK(holds("each((name, html) => 'a'[name](undefined) === html('undefined'))"));
    CHECK(holds("each((name, html) => 'a'[name]({ [Symbol.toPrimitive]: () => null }) === html('null'))"));
}

static void other_values_are_as_they_were(void)
{
    CHECK(holds("each((name, html) => 'a'[name]('') === html('') && 'a'[name]('\"<\"') === html('&quot;<&quot;') && 'a'[name](-0) === html('0') && 'a'[name]([1, [2, null]]) === html('1,2,'))"));
    CHECK(holds("each(name => nameOf(() => 'a'[name](Symbol())) === 'TypeError' && nameOf(() => 'a'[name](Object.create(null))) === 'TypeError')"));
    CHECK(holds("each(name => nameOf(() => 'a'[name]({ toString() { throw new RangeError() } })) === 'RangeError')"));
    CHECK(holds("each(name => { const order = []; String.prototype[name].call({ toString() { order.push(1) } }, { toString() { order.push(2) } }); return order.join() === '1,2' })"));
}

static void the_text_itself_must_be_there(void)
{
    CHECK(holds("Object.keys({ ...withValue, ...without }).length === 13"));
    CHECK(holds("Object.keys({ ...withValue, ...without }).every(name => [null, undefined].every(self => nameOf(() => String.prototype[name].call(self, 'x')) === 'TypeError'))"));
    CHECK(holds("Object.entries(without).every(([name, tag]) => 'a'[name](null) === `<${tag}>a</${tag}>` && 'a'[name]() === `<${tag}>a</${tag}>` && String.prototype[name].call(5) === `<${tag}>5</${tag}>`)"));
}

int main(void)
{
    static const LkTest tests[] = {
        { "prepare", prepare },
        { "a missing value is a text", a_missing_value_is_a_text },
        { "other values are as they were", other_values_are_as_they_were },
        { "the text itself must be there", the_text_itself_must_be_there },
    };
    return run_tests(tests, countof(tests), NULL);
}

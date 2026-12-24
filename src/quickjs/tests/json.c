#include "harness.h"
#include "../glue/json.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

#ifdef FORCE_GC_AT_MALLOC
#define ROUNDS "60"
#define FEW "3"
#define MEMORY_STEP 4000
#define LINE_DEPTH "5000"
#else
#define ROUNDS "4000"
#define FEW "20"
#define MEMORY_STEP 64
#define LINE_DEPTH "50000"
#endif

static JSValue engine_parse(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_json_parse(context, this_value, argc, argv);
}

static JSValue engine_stringify(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_json_stringify(context, this_value, argc, argv);
}

static JSValue is_narrow(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_NewBool(context, JS_VALUE_GET_TAG(argv[0]) == JS_TAG_STRING && !JS_VALUE_GET_STRING(argv[0])->is_wide_char);
}

static const char tools[] =
    "globalThis.engine = { parse: engineParse, stringify: engineStringify };\n"
    "let seed = 1;\n"
    "const random = n => { seed = (seed * 48271) % 2147483647; return seed % n; };\n"
    "const pick = list => list[random(list.length)];\n"
    "const same = (a, b) => {\n"
    "  if (typeof a !== 'object' || a === null || b === null || typeof b !== 'object') return Object.is(a, b);\n"
    "  if (Object.getPrototypeOf(a) !== Object.getPrototypeOf(b) || Array.isArray(a) !== Array.isArray(b)) return false;\n"
    "  const x = Reflect.ownKeys(a), y = Reflect.ownKeys(b);\n"
    "  if (x.length !== y.length) return false;\n"
    "  return x.every((key, i) => {\n"
    "    if (key !== y[i]) return false;\n"
    "    const p = Object.getOwnPropertyDescriptor(a, key), q = Object.getOwnPropertyDescriptor(b, key);\n"
    "    return p.writable === q.writable && p.enumerable === q.enumerable && p.configurable === q.configurable && same(p.value, q.value);\n"
    "  });\n"
    "};\n"
    "const outcome = (json, name, args) => {\n"
    "  try { return { value: json[name](...args) }; }\n"
    "  catch (error) { return { error: name === 'parse' && error instanceof SyntaxError ? ['SyntaxError'] : [error?.name, error?.message, error?.stack] }; }\n"
    "};\n"
    "const show = o => o.error ? o.error.join(' | ') : engine.stringify(o.value);\n"
    "const agree = (name, ...args) => {\n"
    "  const both = [engine, JSON].map(json => outcome(json, name, args));\n"
    "  if (same(both[0].value, both[1].value) && String(both[0].error) === String(both[1].error)) return true;\n"
    "  throw new Error(name + ' of ' + String(args[0]).slice(0, 300) + ': ' + both.map(show).join(' / '));\n"
    "};\n"
    "const B = String.fromCharCode(92), Q = '\"';\n"
    "const characters = ['a', 'b', 'key', ' ', '/', '\\u00e9', '\\u00ff', '\\u0100', '\\u015f', '\\u20ac', '\\ud83d\\ude00', '\\ud83d', '\\ude00', '\\u007f', '\\u2028'];\n"
    "const escapes = ['n', 't', 'r', 'b', 'f', '/', Q, B, 'u0041', 'u00e9', 'u20AC', 'ud83d', 'ude00', 'u0000', 'u001f', 'u0022', 'u005c'].map(e => B + e);\n"
    "const spaces = () => random(4) ? '' : pick([' ', '\\n', '\\r\\n', '\\t', '  ', '\\r']);\n"
    "const text = kinds => {\n"
    "  let out = '';\n"
    "  for (let n = random(random(5) ? 6 : 40); n > 0; n--) {\n"
    "    const kind = random(10);\n"
    "    out += kind < 6 ? pick(['a', 'b', 'cd', 'word', ' ', '0', '-']) : kind < 8 && kinds > 1 ? pick(characters) : kinds > 0 ? pick(escapes) : 'x';\n"
    "  }\n"
    "  return Q + out + Q;\n"
    "};\n"
    "const digits = n => Array.from({ length: n }, () => random(10)).join('');\n"
    "const numeral = () => {\n"
    "  let out = random(3) ? '' : '-';\n"
    "  out += pick(['0', '1', '7', '10', '2147483647', '2147483648', '4294967296', '9007199254740993', '1' + digits(random(25)), '9' + digits(random(9))]);\n"
    "  if (random(2)) out += '.' + digits(1 + random(random(4) ? 6 : 25));\n"
    "  if (!random(3)) out += pick(['e', 'E']) + pick(['', '+', '-']) + digits(1 + random(random(5) ? 2 : 4));\n"
    "  return out;\n"
    "};\n"
    "const names = ['id', 'name', 'value', 'tags', 'nested', '__proto__', 'constructor', 'toJSON', 'length', '', '0', '1', '12', '01', '4294967295', '4294967294', '2147483648', '99999999999', '-1', 'a long property name', '\\u015fehir', 'caf\\u00e9'];\n"
    "const document = (depth, kinds) => {\n"
    "  const kind = random(depth > 0 ? 10 : 5);\n"
    "  if (kind === 0) return pick(['true', 'false', 'null']);\n"
    "  if (kind < 3) return numeral();\n"
    "  if (kind < 5) return text(kinds);\n"
    "  const items = [];\n"
    "  if (kind < 7) {\n"
    "    for (let n = random(6); n > 0; n--) items.push(spaces() + document(depth - 1, kinds) + spaces());\n"
    "    return '[' + spaces() + items.join(',') + spaces() + ']';\n"
    "  }\n"
    "  const record = random(3) ? ['id', 'name', 'value', 'tags', 'nested'].slice(0, 1 + random(5)) : null;\n"
    "  for (let n = record ? record.length : random(random(8) ? 6 : 40), i = 0; i < n; i++) {\n"
    "    const key = record ? Q + record[i] + Q : random(4) ? Q + pick(kinds > 1 ? names : names.slice(0, -2)) + Q : text(kinds);\n"
    "    items.push(spaces() + key + spaces() + ':' + spaces() + document(depth - 1, kinds) + spaces());\n"
    "  }\n"
    "  return '{' + spaces() + items.join(',') + spaces() + '}';\n"
    "};\n"
    "const damage = source => {\n"
    "  const at = random(source.length + 1);\n"
    "  switch (random(5)) {\n"
    "    case 0: return source.slice(0, at);\n"
    "    case 1: return source.slice(0, at) + source.slice(at + 1);\n"
    "    case 2: return source.slice(0, at) + pick([',', ':', Q, B, '{', '}', '[', ']', '0', '-', '.', 'e', 'x', 'null', '\\0', '\\n', '\\v', '\\ufeff', '\\u00a0', '\\u0130', '\\ud800', '\\'', '//', '+']) + source.slice(at);\n"
    "    case 3: return source.slice(0, at) + source.slice(at + random(10));\n"
    "    default: return source.slice(at) + source.slice(0, at);\n"
    "  }\n"
    "};\n";

static void prepare(void)
{
    CHECK(json_install(ctx));
    give("engineParse", lk_own(ctx, JS_NewCFunction(ctx, engine_parse, "parse", 2)));
    give("engineStringify", lk_own(ctx, JS_NewCFunction(ctx, engine_stringify, "stringify", 3)));
    give("isNarrow", lk_own(ctx, JS_NewCFunction(ctx, is_narrow, "isNarrow", 1)));
    CHECK(js(tools) != LK_EMPTY);
}

static void replaces_the_functions_of_the_realm(void)
{
    CHECK(holds("JSON.parse !== engine.parse && JSON.parse('[1]')[0] === 1"));
    CHECK(!json_install(ctx));
    CHECK(holds("Reflect.ownKeys(JSON).map(String).join() === 'isRawJSON,parse,rawJSON,stringify,Symbol(Symbol.toStringTag)'"));
    CHECK(holds("JSON.parse.length === 2 && JSON.parse.name === 'parse' && JSON.stringify.length === 3 && JSON.stringify.name === 'stringify'"));
    CHECK(holds("(d => d.writable && d.configurable && !d.enumerable)(Object.getOwnPropertyDescriptor(JSON, 'parse'))"));
    CHECK(holds("(d => d.writable && d.configurable && !d.enumerable)(Object.getOwnPropertyDescriptor(globalThis, 'JSON'))"));
    CHECK(holds("Object.prototype.toString.call(JSON) === '[object JSON]'"));
}

static void parses_as_the_engine_does(void)
{
    CHECK(holds("for (let i = 0; i < " ROUNDS "; i++) agree('parse', spaces() + document(4, i % 3) + spaces()); true"));
    CHECK(holds("['', ' ', 'nul', 'truex', 'nullnull', '-', '-0', '-0.0', '0e5', '-0e-5', '01', '1.', '.5', '1e', '1e+', '+1', 'NaN', '1e400', '-1e400', '5e-324', '2e-324',"
                "'[', ']', '{', '}', '[,]', '[1,]', '{,}', '{\"a\"}', '{\"a\":}', '{\"a\":1,}', '{\"a\":1 \"b\":2}', '{a:1}', '[1 2]', '1 2', Q, Q + B, Q + B + Q, Q + B + 'u12' + Q, Q + B + 'x' + Q,"
                "'{\"a\":1,\"a\":{\"b\":2},\"c\":3,\"a\":4}', '{\"__proto__\":[1]}', '{\"2\":0,\"1\":0,\"b\":0,\"a\":0}', '[[],{},[{}]]'].every(t => agree('parse', t))"));
    CHECK(holds("[Q, B, B + 'n'].every(c => agree('parse', '[{' + Q + 'a' + B + (c === B + 'n' ? 'n' : c) + 'b' + Q + ':1},{' + Q + 'a' + (c === B + 'n' ? '\\n' : c) + 'b' + Q + ':2}]'))"));
    CHECK(holds("[undefined, null, true, 1.5, {}, [], [1], Symbol('s'), { toString() { return '[2]'; } }, { toString() { throw new RangeError('no'); } }, 'a'.repeat(9000) + 1].every(v => agree('parse', v))"));
}

static void finds_the_same_mistakes(void)
{
    CHECK(holds("for (let i = 0; i < " ROUNDS "; i++) agree('parse', damage(document(3, i % 3))); true"));
    CHECK(holds("for (let i = 0; i < 300; i++) agree('parse', '{\"a\":1,\\n\"b\":[1,2,3],\"c\":{\"d\":' + damage('\"text\"') + '}}'); true"));
}

static void reads_numbers_exactly(void)
{
    CHECK(holds("for (let i = 0; i < 5 * " ROUNDS "; i++) { const n = numeral(); if (!Object.is(JSON.parse(n), engine.parse(n))) throw new Error(n); } true"));
    CHECK(holds("for (let i = 0; i < 4 * " ROUNDS "; i++) {"
                "  const n = pick(['1', '9', '4503599627370497', '9007199254740991', '9007199254740993', '1844674407370955161', '1000000000000000000']) + digits(random(3));"
                "  const at = random(n.length), t = (n.slice(0, at) || '0') + '.' + n.slice(at);"
                "  if (!Object.is(JSON.parse(t), engine.parse(t))) throw new Error(t);"
                "} true"));
    CHECK(json_scale_down(9007199254740993ull * 10, 1) == 9007199254740992.0);
    CHECK(json_scale_down(9007199254740995ull * 10, 1) == 9007199254740996.0);
    CHECK(json_scale_down(9007199254740993ull * 10 + 1, 1) == 9007199254740994.0);
    CHECK(json_scale_down(UINT64_MAX, 19) == strtod("1.8446744073709551615", NULL));
    CHECK(json_scale_down(1, 19) == 1e-19);
    give("five", lk_own(ctx, json_parse(ctx, lk_decode(js("'[5,5.0,-0]'")))));
    CHECK(JS_VALUE_GET_TAG(JS_VALUE_GET_OBJ(lk_decode(js("five")))->u.array.u.values[0]) == JS_TAG_INT);
}

static void gives_objects_that_work_on(void)
{
    CHECK(holds("(() => { const list = JSON.parse('[{\"a\":1,\"b\":2},{\"a\":3,\"b\":4},{\"a\":5}]');"
                "list[0].c = 1; delete list[1].a; list[1].a = 9; list[2].b = 6; list.push(7);"
                "return engine.stringify(list) === '[{\"a\":1,\"b\":2,\"c\":1},{\"b\":4,\"a\":9},{\"a\":5,\"b\":6},7]'; })()"));
    CHECK(holds("(() => { const list = JSON.parse('[1,2,3]'); list.length = 1; list[3] = 4; return engine.stringify(list) === '[1,null,null,4]'; })()"));
    CHECK(holds("isNarrow(JSON.parse(Q + 'caf\\u00e9' + B + 'u00e9' + Q)) && isNarrow(JSON.parse('[\"\\u20ac\",\"abc\"]')[1])"));
    CHECK(holds("(() => { const big = '{' + Array.from({ length: 3000 }, (_, i) => Q + 'key' + i % 2000 + Q + ':' + i).join() + '}'; return agree('parse', big); })()"));
    CHECK(holds("(() => { const n = 20000; let v = JSON.parse('['.repeat(n) + ']'.repeat(n)), depth = 0; while (v) { v = v[0]; depth++; } return depth === n; })()"));
    CHECK(holds("(() => { try { JSON.parse('['.repeat(20000) + '{') } catch (error) { return error.message === \"JSON Parse error: Expected '}'\" } })()"));
}

static void leaves_the_collector_as_it_was(void)
{
#ifndef FORCE_GC_AT_MALLOC
    size_t threshold = rt->malloc_gc_threshold;
    LkValue text = js("'[' + Array.from({ length: 5000 }, () => '{\"a\":[]}').join() + ']'");
    rt->malloc_gc_threshold = threshold = rt->malloc_state.malloc_size + 100000;
    CHECK(lk_own(ctx, json_parse(ctx, lk_decode(text))) != LK_EMPTY);
    CHECK(rt->malloc_gc_threshold == threshold);
    CHECK(rt->malloc_state.malloc_size > threshold);
    JS_RunGC(rt);
    size_t young = rt->young_threshold = rt->malloc_state.malloc_size + 100000;
    CHECK(lk_own(ctx, json_parse(ctx, lk_decode(text))) != LK_EMPTY);
    CHECK(rt->malloc_state.malloc_size > young && rt->young_threshold == young);
#endif
}

static void fails_cleanly_without_memory(void)
{
    LkValue text = js("engine.stringify(Array.from({ length: 80 }, (_, i) => ({ ['k' + i]: 'text' + i, n: [i, i / 7, 'a' + B + Q + 'long enough to be alone'] })))");
    LkValue value = js("JSON.parse(engine.stringify(Array.from({ length: 80 }, (_, i) => ({ ['k' + i]: 'text' + i, n: [i, i / 7] }))))");
    int failed = 0;
    for (size_t extra = 0; extra < 40000; extra += MEMORY_STEP) {
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + extra);
        JSValue result = extra / MEMORY_STEP % 2 ? json_parse(ctx, lk_decode(text)) : json_stringify(ctx, lk_decode(value), JS_UNDEFINED, JS_UNDEFINED);
        JS_SetMemoryLimit(rt, 0);
        if (JS_IsException(result)) {
            failed++;
            CHECK(JS_HasException(ctx));
            JS_FreeValue(ctx, JS_GetException(ctx));
        }
        JS_FreeValue(ctx, result);
    }
    CHECK(failed > 3);
}

static void keeps_only_the_last_value_of_a_key(void)
{
#ifndef FORCE_GC_AT_MALLOC
    JSValue text = JS_ToString(ctx, lk_decode(js("'{' + '\"a\":[],\"b\":{\"c\":[1]},'.repeat(100000) + '\"d\":1}'")));
    JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + 2000000);
    JSValue result = json_parse(ctx, text);
    JS_SetMemoryLimit(rt, 0);
    JS_FreeValue(ctx, text);
    give("last", lk_own(ctx, result));
    CHECK(holds("engine.stringify(last) === '{\"a\":[],\"b\":{\"c\":[1]},\"d\":1}'"));
#endif
}

static void hands_a_reviver_to_the_engine(void)
{
    CHECK(holds("(() => { const run = json => { const log = [];"
                "const value = json.parse('{\"a\":[1,2.50],\"b\":\"x\"}', function (key, v, context) { log.push(key, context.source, Array.isArray(this)); return key === '0' ? undefined : v; });"
                "return engine.stringify([value, log]); }; return run(JSON) === run(engine) && run(JSON).includes('2.50'); })()"));
    CHECK(holds("agree('parse', '[1]', 5) && agree('parse', '[1]', {})"));
}

static void reads_text_of_rust(void)
{
    static const uint16_t wide[] = { '[', '"', 0x20ac, '"', ',', '1', '2', ']' };
    static const uint8_t latin1[] = { '"', 0xe9, '"' };
    static const char utf8[] = "{\"caf\xc3\xa9\":\"\xe2\x82\xac\"}";
    static const char ascii[] = "{\"plain\":[1,true,null]} trailing";
    give("wide", lk_own(ctx, json_parse_characters(ctx, wide, countof(wide), true)));
    CHECK(holds("wide[0] === '\\u20ac' && wide[1] === 12"));
    give("latin", lk_own(ctx, json_parse_characters(ctx, latin1, sizeof(latin1), false)));
    CHECK(holds("latin === '\\u00e9'"));
    give("utf8", lk_own(ctx, json_parse_slice(ctx, (EncodedSlice){ (const uint8_t *)((uintptr_t)utf8 | LK_SLICE_UTF8), strlen(utf8) })));
    CHECK(holds("utf8['caf\\u00e9'] === '\\u20ac'"));
    give("ascii", lk_own(ctx, json_parse_slice(ctx, (EncodedSlice){ (const uint8_t *)((uintptr_t)ascii | LK_SLICE_UTF8), 23 })));
    CHECK(holds("ascii.plain.length === 3 && ascii.plain[2] === null"));
    give("units", lk_own(ctx, json_parse_slice(ctx, (EncodedSlice){ (const uint8_t *)((uintptr_t)wide | LK_SLICE_UTF16), countof(wide) })));
    CHECK(holds("units[1] === 12"));
    CHECK(JS_IsException(json_parse_slice(ctx, (EncodedSlice){ (const uint8_t *)ascii, strlen(ascii) })));
    CHECK(threw("SyntaxError"));
    CHECK(JS_IsException(json_parse_characters(ctx, wide, countof(wide) - 1, true)));
    CHECK(threw("SyntaxError"));
    CHECK(JS_IsException(json_parse_characters(ctx, "", 0, false)));
    CHECK(threw("SyntaxError"));
}

static const char graphs[] =
    "const build = log => {\n"
    "  const made = [];\n"
    "  const label = v => { try { return typeof v === 'symbol' ? 'symbol' : Array.isArray(v) ? 'array' : typeof v; } catch { return 'revoked'; } };\n"
    "  const make = depth => {\n"
    "    const kind = random(depth > 0 ? 34 : 14);\n"
    "    switch (kind) {\n"
    "      case 0: return pick([true, false, null, undefined]);\n"
    "      case 1: return pick([0, -0, 1.5, -2147483648, 2147483648, 1e21, 1e-7, NaN, Infinity, 0.1 + 0.2, 1e15, 123456789012345, 19.99, -0.000001, 999999999.5]);\n"
    "      case 2: return random(1000000) / pick([1, 2, 7, 10, 100, 1000, 1e9]);\n"
    "      case 3: return Symbol('s');\n"
    "      case 4: return () => 1;\n"
    "      case 5: return random(6) ? 'x' : pick([1n, 12345678901234567890n]);\n"
    "      case 6: return 'left'.repeat(random(3000)) + Q + 'right'.repeat(random(3000));\n"
    "      case 7: return new String(pick(characters) + Q);\n"
    "      case 8: return new Number(random(100) / 4);\n"
    "      case 9: return pick([new Boolean(false), new Date(random(1e9)), /x/g, new Map([[1, 2]]), new Uint8Array([1, 2]), JSON.rawJSON('1e5'), Object(Symbol('t'))]);\n"
    "      case 10: case 11: case 12: case 13: return JSON.parse(text(2));\n"
    "      case 14: return made.length ? pick(made) : 1;\n"
    "      case 15: { const o = { toJSON(key) { log.push('toJSON', key, this === o); return random(2) ? child : undefined; } }, child = make(depth - 1); return o; }\n"
    "      case 16: { const child = make(depth - 1); const change = random(3); return { get late() {\n"
    "        log.push('get late');\n"
    "        if (change === 0) { delete this.after; this.added = 1; }\n"
    "        if (change === 1) Object.defineProperty(this, 'last', { get() { log.push('get last'); return this.after; } });\n"
    "        if (change === 2) for (let i = 0; i < 12; i++) delete this['p' + i];\n"
    "        return child;\n"
    "      }, p0: 0, p1: 1, p2: 2, p3: 3, p4: 4, p5: 5, p6: 6, p7: 7, p8: 8, p9: 9, p10: 10, p11: 11, after: 2, last: 3 }; }\n"
    "      case 17: return new Proxy(make(depth - 1) ?? {}, trace);\n"
    "      case 18: { const a = [make(depth - 1), , make(depth - 1)]; if (random(2)) a.length = 6; if (random(2)) a[9] = 1; return a; }\n"
    "      case 19: { class Point { constructor() { this.x = 1; this.y = make(depth - 1); } get z() { return 3; } } return new Point(); }\n"
    "      case 20: { const o = { a: 1, b: 2, c: 3 }; delete o[pick(['a', 'b', 'c'])]; o.d = make(depth - 1); return o; }\n"
    "      case 21: return Object.create(random(2) ? null : { inherited: 1, toJSON: 5 }, { hidden: { value: 1 }, shown: { value: make(depth - 1), enumerable: true }, [Symbol('k')]: { value: 1, enumerable: true } });\n"
    "      case 22: { const a = [1, 2, 3]; Object.defineProperty(a, 1, { get() { log.push('get 1'); a.length = 2; return 'cut'; }, enumerable: true }); return a; }\n"
    "      case 23: return Object.assign([1, 2], { toJSON(key) { log.push('array toJSON', key); return [key]; } });\n"
    "      case 24: { const error = { toJSON() { throw new RangeError('refused'); } }; return random(4) ? 1 : error; }\n"
    "      default: {\n"
    "        const o = random(2) ? {} : [];\n"
    "        made.push(o);\n"
    "        for (let n = random(6); n > 0; n--) { const v = make(depth - 1); if (Array.isArray(o)) o.push(v); else o[random(3) ? pick(names) : JSON.parse(text(2))] = v; }\n"
    "        if (random(12)) made.pop();\n"
    "        return o;\n"
    "      }\n"
    "    }\n"
    "  };\n"
    "  const trace = new Proxy({}, { get: (_, trap) => (target, ...rest) => { log.push(trap, typeof rest[0] === 'symbol' ? 'symbol' : rest[0]); return Reflect[trap](target, ...rest); } });\n"
    "  const value = random(20) ? make(5) : new Proxy({ a: make(2), 1: 2 }, trace);\n"
    "  const replacer = pick([undefined, undefined, undefined, null, 5, {},\n"
    "    function (key, v) { log.push('replacer', key, label(v), label(this)); return key === 'id' ? undefined : typeof v === 'bigint' ? String(v) : v; },\n"
    "    ['id', 'name', 'x', 1, 'id', new String('value'), new Number(12), true, {}, 'shown', 'a', 'late', 'added'], []]);\n"
    "  const space = pick([undefined, undefined, undefined, 0, 1, 2, 4.9, 11, -3, NaN, '\\t', '--', '\\u20ac ', 'twelve chars', '', true, new Number(3), new String('ab'), {}]);\n"
    "  return [value, replacer, space];\n"
    "};\n"
    "const compareOnce = start => {\n"
    "  const runs = [engine, JSON].map(json => {\n"
    "    seed = start;\n"
    "    const log = [];\n"
    "    let args;\n"
    "    try { args = build(log); } catch (error) { return ['not built']; }\n"
    "    const after = seed, result = outcome(json, 'stringify', args);\n"
    "    return [typeof result.value, result.value, String(result.error), log.join('|'), result.value === undefined || isNarrow(result.value), after];\n"
    "  });\n"
    "  if (runs[0].every((part, i) => part === runs[1][i])) return runs[0].length > 1;\n"
    "  throw new Error('seed ' + start + ': ' + runs.map(run => run.join(' ~ ').slice(0, 400)).join(' /// '));\n"
    "};\n";

static void writes_as_the_engine_does(void)
{
    CHECK(js(graphs) != LK_EMPTY);
    CHECK(holds("(() => { let compared = 0; for (let i = 1; i <= " ROUNDS "; i++) compared += compareOnce(i * 7919); return compared > " ROUNDS " * 0.8; })()"));
    CHECK(holds("for (let i = 0; i < " ROUNDS "; i++) { const v = engine.parse(document(4, i % 3)); agree('stringify', v); agree('stringify', v, null, i % 5); } true"));
#ifndef FORCE_GC_AT_MALLOC
    CHECK(holds("(() => { let deep = []; for (let i = 0; i < 60000; i++) deep = i % 2 ? { deep } : [deep]; return agree('stringify', deep) && agree('stringify', deep, null, 1); })()"));
#endif
    CHECK(holds("(() => { const loop = { a: [] }; loop.a.push({ loop }); return agree('stringify', loop); })()"));
    CHECK(holds("agree('stringify') && agree('stringify', undefined) && agree('stringify', () => 1) && agree('stringify', Symbol('a')) && agree('stringify', 1n)"));
}

static void writes_numbers_as_the_engine_does(void)
{
    CHECK(holds("for (let i = 0; i < 2 * " ROUNDS "; i++) {"
                "  const n = (random(2) ? 1 : -1) * (random(2147483646) + random(1000) / 1000) * 10 ** (random(30) - 18);"
                "  for (const v of [n, Math.round(n * 100) / 100, Math.trunc(n), Number(n.toFixed(6)), Number(n.toPrecision(15))])"
                "    if (JSON.stringify(v) !== String(v) && !(v === 0)) throw new Error(String(v));"
                "} true"));
}

static void writes_every_character(void)
{
    CHECK(holds("(() => { let all = ''; for (let c = 0; c < 65536; c++) all += String.fromCharCode(c);"
                "return agree('stringify', all) && agree('stringify', [all.slice(0, 256), all, 'narrow after wide' + Q]) && agree('stringify', { [all.slice(0, 256)]: 1, [all]: 2 })"
                "&& JSON.parse(JSON.stringify(all)) === all; })()"));
}

static void raw_json_refuses_in_the_words_of_bun(void)
{
    js("globalThis.refused = (text) => { try { JSON.rawJSON(text); return 'accepted' } catch (error) { return error.name + ': ' + error.message } }");
    CHECK(holds("refused('') === 'SyntaxError: JSON.rawJSON cannot accept empty string'"));
    CHECK(holds("refused(' 1 ') === `SyntaxError: JSON.rawJSON cannot accept string starting with ' '`"));
    CHECK(holds("refused('1\\n') === `SyntaxError: JSON.rawJSON cannot accept string ending with '\\n'`"));
    CHECK(holds("['{', '{}', '[1]', {}].every((text) => refused(text) === 'SyntaxError: JSON Parse error: Could not parse value expression')"));
    CHECK(holds("['1x', '1 2', '01', '1e', '1,', 'nullx'].every((text) => refused(text) === 'SyntaxError: JSON Parse error: Unexpected content at end of JSON literal')"));
    CHECK(holds("refused(undefined) === `SyntaxError: JSON Parse error: Unexpected identifier \"undefined\"`"));
    CHECK(holds("refused('\\u044f') === `SyntaxError: JSON Parse error: Unrecognized token '\\u044f'`"));
    CHECK(holds("refused('\\\"a') === 'SyntaxError: JSON Parse error: Unterminated string'"));
    CHECK(holds("refused({ toString() { throw new RangeError('mine') } }) === 'RangeError: mine'"));
    CHECK(holds("['1', '-1e5', 'true', 'null', `\"\\u0100\"`].every((text) => JSON.stringify(JSON.rawJSON(text)) === text && JSON.isRawJSON(JSON.rawJSON(text)))"));
    js("delete globalThis.refused");
}

/// The words are those of the stock Bun 1.5.0.
static void mistakes_have_the_words_of_bun(void)
{
    js("globalThis.mistakes = [\n"
        "  ['', 'Unexpected EOF'],\n"
        "  ['{', 'Expected \\'}\\''],\n"
        "  ['[1', 'Expected \\']\\''],\n"
        "  ['[1,', 'Unexpected EOF'],\n"
        "  ['[1,]', 'Unexpected comma at the end of array expression'],\n"
        "  ['{\"a\"', 'Expected \\':\\' before value in object property definition'],\n"
        "  ['{\"a\":', 'Unexpected EOF'],\n"
        "  ['{\"a\":1', 'Expected \\'}\\''],\n"
        "  ['{\"a\":1,}', 'Property name must be a string literal'],\n"
        "  ['{\"a\":1,2', 'Property name must be a string literal'],\n"
        "  ['{a:1}', 'Expected \\'}\\''],\n"
        "  ['[\\'a\\']', 'Single quotes (\\') are not allowed in JSON'],\n"
        "  ['\"abc', 'Unterminated string'],\n"
        "  ['\"a\\u000ab\"', 'Unterminated string'],\n"
        "  ['\"\\\\x\"', 'Invalid escape character x'],\n"
        "  ['\"\\\\u12', '\\\\u must be followed by 4 hex digits'],\n"
        "  ['\"\\\\u12G4\"', '\"\\\\u12G4\" is not a valid unicode escape'],\n"
        "  ['1.', 'Invalid digits after decimal point'],\n"
        "  ['-', 'Invalid number'],\n"
        "  ['1e', 'Unable to parse JSON string'],\n"
        "  ['01', 'Unable to parse JSON string'],\n"
        "  ['[1 2]', 'Expected \\']\\''],\n"
        "  ['nul', 'Unexpected identifier \"nul\"'],\n"
        "  ['undefined', 'Unexpected identifier \"undefined\"'],\n"
        "  ['trues', 'Unable to parse JSON string'],\n"
        "  ['[1}', 'Expected \\']\\''],\n"
        "  ['{\"a\":1]', 'Expected \\'}\\''],\n"
        "  ['}', 'Unexpected token \\'}\\''],\n"
        "  ['[,', 'Unexpected token \\',\\''],\n"
        "  ['[:', 'Unexpected token \\':\\''],\n"
        "  ['#', 'Unrecognized token \\'#\\''],\n"
        "  ['/', 'Unrecognized token \\'/\\''],\n"
        "  ['\\u00e9', 'Unrecognized token \\'\\u00e9\\''],\n"
        "  ['\"\\\\\\u044f\"', 'Invalid escape character \\u044f'],\n"
        "  ['\\u044f', 'Unrecognized token \\'\\u044f\\''],\n"
        "  ['{} x', 'Unable to parse JSON string'],\n"
        "  ['{\"a\":1 \"b\"', 'Expected \\'}\\''],\n"
        "  ['=', 'Unexpected token \\'=\\''],\n"
        "  ['(', 'Unexpected token \\'(\\''],\n"
        "  ['[[1,2],{\"a\":[}]}', 'Unexpected token \\'}\\''],\n"
        "]");
    CHECK(holds("mistakes.map(([text, words]) => { try { JSON.parse(text); return text + ' is accepted' } catch (error) {"
                "  return error instanceof SyntaxError && error.message === 'JSON Parse error: ' + words ? '' : text + ': ' + error.message } }).join('') === ''"));
    CHECK(holds("mistakes.every(([text, words]) => { try { JSON.parse(text, () => { throw 1 }) } catch (error) { return error instanceof SyntaxError && error.message === 'JSON Parse error: ' + words } })"));
    CHECK(holds("(() => { try { JSON.parse('[1]', () => { throw new SyntaxError('mine') }) } catch (error) { return error.message === 'mine' } })()"));
    CHECK(holds("(() => { let count = 0; try { JSON.parse({ toString() { count++; return '{' } }, () => 1) } catch { return count === 1 } })()"));
    CHECK(holds("(() => { try { JSON.parse('x'.repeat(1000)) } catch (error) { return error.message.length === 1000 + 'JSON Parse error: Unexpected identifier \"\"'.length } })()"));
    CHECK(holds("(() => { try { JSON.parse('{') } catch (error) { const { writable, enumerable, configurable } = Object.getOwnPropertyDescriptor(error, 'message');"
                "  return writable && !enumerable && configurable } })()"));
    js("delete globalThis.mistakes");
}

static bool js_is(const char *expression, const char *expected)
{
    LkValue result = js(expression);
    if (result == LK_EMPTY) {
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        printf("     threw: %s\n", text ? text : "?");
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, error);
        return false;
    }
    const char *text = JS_ToCString(ctx, lk_decode(result));
    bool is_same = text && !strcmp(text, expected);
    if (!is_same)
        printf("     is: %s\n", text ? text : "?");
    JS_FreeCString(ctx, text);
    return is_same;
}

#define IS(expression, expected) CHECK(js_is(expression, expected))

static JSValue collect_now(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_RunGC(context->rt);
    return JS_UNDEFINED;
}

static JsonTemplate *template_of(const char *object)
{
    return json_template_of(rt, JS_VALUE_GET_OBJ(lk_decode(js(object)))->shape);
}

/// The names of a layout are written in one piece from the third time on. Whatever a script does in between has to be seen.
static void remembers_the_names_of_a_layout(void)
{
    JSValue function = JS_NewCFunction(ctx, collect_now, "collectNow", 0);
    give("collectNow", lk_peek(function));
    JS_FreeValue(ctx, function);
    js("globalThis.all = o => { for (let i = 0; i < 4; i++) agree('stringify', o); return true }; undefined");
#ifndef FORCE_GC_AT_MALLOC
    collect();
    CHECK(rt->json_memory == NULL);
    js("globalThis.plain = { id: 1, name: 'n', nothing: undefined, inner: { deep: [1.5, null, true] } }; JSON.stringify(plain); undefined");
    CHECK(template_of("plain") == NULL && rt->json_memory->templates_made == 0);
    js("JSON.stringify(plain)");
    CHECK(template_of("plain") && template_of("plain.inner") && template_of("plain")->proto_shape);
    CHECK(rt->json_memory->templates_made == 2);
    CHECK(holds("for (let i = 0; i < 50; i++) JSON.stringify({ id: i, name: 'm', nothing: 1, inner: plain.inner }); true"));
    CHECK(rt->json_memory->templates_made == 2);
#endif
    CHECK(holds("all({ first: undefined, second: 2 }) && all({ first: undefined }) && all({ a: 'x', b: -2147483648, c: 2147483647, d: 0, e: -1, f: 10, g: 99999 })"));
    CHECK(holds("all({ a_name_of_more_than_sixteen: 1, 'another one that is far longer than that': { a_name_of_twelv: '', a_name_of_twelve: '' } })"));
    CHECK(holds("all({ 'caf\u00e9': 1 }) && all({ '\u20ac': 1 }) && all({ 'q\"': 1 }) && all({ b: 1, 0: 2, '01': 3 }) && all({ '': 1 }) && all({ __proto__: null, a: 1 })"));
    CHECK(holds("all({ a: '\u20ac', b: 'narrow', c: { d: '\u015f', e: 1 }, f: 'x' }) && all({ s: Symbol(), f() {}, u: undefined, z: 1 }) && all({ get a() { return 1 }, b: 2 })"));
    CHECK(holds("Array.from({ length: " FEW " }, (_, n) => 'abcdefghijklmnopqrst'.slice(0, 7 * n % 20)).every(t => [t, t + Q, Q + t, t + '\\n', B + t, t + '\\u0000' + t, t + '\u00e9'].every(v => all({ v, w: v })))"));
    CHECK(holds("all({ a: 1, b: { toJSON() { collectNow(); return 'x' } }, c: { d: { toJSON() { collectNow() } }, e: 1 }, f: 2 })"));
    CHECK(holds("(() => { const made = () => { const o = { a: 1, b: { toJSON() { delete o.c; o.z = 5; collectNow(); return 'J' } }, c: 3, d: 'end' }; return o };"
                " for (let i = 0; i < 5; i++) if (engine.stringify(made()) !== JSON.stringify(made())) return false; return JSON.stringify(made()) === '{\"a\":1,\"b\":\"J\",\"d\":\"end\"}' })()"));
    CHECK(holds("(() => { const made = () => { const o = { a: 1, b: { toJSON() { o.d = 'changed' } }, d: 3 }; return o }; for (let i = 0; i < 5; i++) if (JSON.stringify(made()) !== '{\"a\":1,\"d\":\"changed\"}') return false; return true })()"));
    CHECK(holds("(() => { const made = () => { const o = { a: 1, b: { toJSON() { delete o.c; delete o.d; o.d = 'late'; o.c = 'later' } }, c: 3, d: 4 }; return o };"
                " for (let i = 0; i < 5; i++) if (JSON.stringify(made()) !== '{\"a\":1,\"c\":\"later\",\"d\":\"late\"}') return false; return true })()"));
    CHECK(holds("(() => { const made = () => { const o = { a: 1, b: { toJSON() { Object.defineProperty(o, 'c', { get: () => 'got' }) } }, c: 3 }; return o };"
                " for (let i = 0; i < 5; i++) if (JSON.stringify(made()) !== '{\"a\":1,\"c\":\"got\"}') return false; return true })()"));
    CHECK(holds("(() => { const o = { p: 1, q: { r: 2 } }; all(o); Object.prototype.toJSON = function () { return 'P' }; try { return all(o) && JSON.stringify(o) === '\"P\"' } finally { delete Object.prototype.toJSON } })()"));
    CHECK(holds("(() => { const o = { p: 1, q: { r: 2 } }; all(o); Object.defineProperty(Object.prototype, 'toJSON', { configurable: true, get() { return () => 'G' } }); try { return JSON.stringify(o) === '\"G\"' && JSON.stringify([o]) === '\"G\"' } finally { delete Object.prototype.toJSON } })()"));
    CHECK(holds("(() => { const o = { p: 1, q: 2 }; all(o); const other = { p: 1, q: 2 }; Object.setPrototypeOf(other, { toJSON: () => 'other' }); return JSON.stringify([other, o]) === '[\"other\",{\"p\":1,\"q\":2}]' })()"));
    CHECK(holds("(() => { const o = { p: 1, q: 2 }; all(o); Object.defineProperty(o, 'p', { enumerable: false }); return all(o) && JSON.stringify(o) === '{\"q\":2}' })()"));
    CHECK(holds("(() => { const o = { p: 1, q: { toJSON() { throw new RangeError('no') } } }; return all(o) })()"));
    CHECK(holds("(() => { const o = { a: 1 }; o.self = o; for (let i = 0; i < 4; i++) try { JSON.stringify(o); return false } catch (e) { if (e.name !== 'TypeError') return false } return true })()"));
    CHECK(holds("agree('stringify', Object.fromEntries(Array.from({ length: 200 }, (_, i) => ['n' + i, i]))) && all(Object.fromEntries(Array.from({ length: 48 }, (_, i) => ['name of property ' + i, i])))"));
    CHECK(holds("all(new (class { a = 1; b = 2 })) && all(new (class { a = 1; toJSON() { return [this.a] } })) && all(new Date(0)) && all([new Number(1), new String('s'), new Boolean(false)])"));
#ifndef FORCE_GC_AT_MALLOC
    JSObject *objects[2] = { JS_VALUE_GET_OBJ(lk_decode(js("globalThis.one = { x0: 1 }"))), NULL };
    for (int i = 1; i < 4000 && !objects[1]; i++) {
        char source[64];
        snprintf(source, sizeof(source), "globalThis.two = { x%d: 1 }", i);
        JSObject *p = JS_VALUE_GET_OBJ(lk_decode(js(source)));
        if ((uint32_t)(p->shape->hash * 0x9e3779b1u) >> 25 == (uint32_t)(objects[0]->shape->hash * 0x9e3779b1u) >> 25)
            objects[1] = p;
    }
    CHECK(objects[1] != NULL);
    collect();
    js("for (let i = 0; i < 100; i++) { JSON.stringify(one); JSON.stringify(two) }");
    CHECK(template_of("one") && template_of("two") && template_of("one") != template_of("two") && rt->json_memory->templates_made == 2);
    js("delete globalThis.one; delete globalThis.two");
    js("for (let i = 0; i < 1000; i++) { const o = { ['k' + i]: 1 }; JSON.stringify(o); JSON.stringify(o) }");
    CHECK(rt->json_memory->templates_made == JSON_TEMPLATE_LIMIT);
#endif
    js("delete globalThis.plain; delete globalThis.all; delete globalThis.collectNow");
    collect();
    CHECK(rt->json_memory == NULL);
}

/// The layouts of one document are the guess for the next one. A guess is compared, and it must not hold much.
static void remembers_layouts_between_documents(void)
{
    CHECK(holds("['{\"a\":1,\"b\":[{\"c\":1,\"d\":2}]}', '{\"a\":1,\"b\":[{\"d\":1,\"c\":2},{\"c\":1}]}', '{\"b\":1}', '{\"a\":1,\"a\":2}', '{}', '{\"a\":1,\"b\":2,\"c\":3}', '{\"a\":{\"a\":{\"a\":{}}}}', '{\"\\\\u0061\":1,\"b\":2}', '{\"0\":1,\"a\":2}', '{\"\\u20ac\":1,\"a\":2}']"
                ".slice(-" FEW ").every((t, i, all) => all.every(u => agree('parse', t) && agree('parse', u) && agree('parse', t)))"));
    CHECK(holds("(() => { const t = '{\"p\":1,\"q\":{\"r\":2}}'; for (let i = 0; i < 5; i++) { const o = JSON.parse(t); if (Object.isFrozen(o) || Object.keys(o).join() !== 'p,q') return false;"
                " o.extra = 1; delete o.p; Object.freeze(o.q); Object.defineProperty(o, 'q', { enumerable: false }) } return agree('parse', t) })()"));
    CHECK(holds("['{\"p\":1,\"q\":}', '{\"p\":1,\"q\":{\"r\":2', '{\"p\":1 \"q\"', '{\"p\":1,\"q\":{\"r\":2}}'].every(t => agree('parse', t))"));
#ifndef FORCE_GC_AT_MALLOC
    collect();
    LkValue one = js("JSON.parse('{\"p\":1,\"q\":{\"r\":2}}')"), two = js("JSON.parse('{\"p\":3,\"q\":{\"r\":4}}')");
    JSObject *first = JS_VALUE_GET_OBJ(lk_decode(one));
    CHECK(rt->json_memory && rt->json_memory->sites[json_site(JS_ATOM_NULL)] == first->shape && JS_VALUE_GET_OBJ(lk_decode(two))->shape == first->shape);

    size_t before = rt->malloc_state.malloc_size, threshold = rt->malloc_gc_threshold;
    rt->malloc_gc_threshold = SIZE_MAX;
    js("globalThis.size = Object.keys(JSON.parse('{' + Array.from({ length: 100000 }, (_, i) => Q + 'a name of its own ' + i + Q + ':1').join() + '}')).length; undefined");
    CHECK(holds("size === 100000") && rt->json_memory->sites[json_site(JS_ATOM_NULL)] == NULL);
    CHECK(rt->malloc_state.malloc_size < before + 2000000);
    rt->malloc_gc_threshold = threshold;

    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    CHECK(json_install(other));
    static const char text[] = "Object.getPrototypeOf(JSON.parse('{\"p\":1,\"q\":{\"r\":2}}').q) === Object.prototype";
    for (int i = 0; i < 3; i++) {
        CHECK(holds(text));
        JSValue result = JS_Eval(other, text, strlen(text), "other.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_VALUE_GET_TAG(result) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(result));
        JS_FreeValue(other, result);
    }
    lk_context_destroy(other);
#endif
    js("delete globalThis.size");
}

static void keeps_the_width_of_long_values(void)
{
    static const char source[] = "'[' + Q + '\\u4e2d' + Q + ',' + Q + 'x'.repeat(16) + Q + ',' + Q + 'x'.repeat(17) + Q + ',' + Q + 'x'.repeat(16) + B + 'u0078' + Q + ',{' + Q + 'k'.repeat(17) + Q + ':1}]'";
    give("widths", lk_own(ctx, json_parse(ctx, lk_decode(js(source)))));
    JSValue *items = JS_VALUE_GET_OBJ(lk_decode(js("widths")))->u.array.u.values;
    CHECK(!JS_VALUE_GET_STRING(items[1])->is_wide_char);
    CHECK(JS_VALUE_GET_STRING(items[2])->is_wide_char);
    CHECK(JS_VALUE_GET_STRING(items[3])->is_wide_char);
    CHECK(holds("widths[2] === 'x'.repeat(17) && widths[3] === widths[2] && widths[4]['k'.repeat(17)] === 1"));
    CHECK(!rt->atom_array[get_shape_prop(JS_VALUE_GET_OBJ(lk_decode(js("widths[4]")))->shape)->atom]->is_wide_char);
    JSValue wide = lk_widen(ctx, JS_NewString(ctx, "[\"short\",\"one that is long enough\"]"));
    CHECK(JS_VALUE_GET_STRING(wide)->is_wide_char);
    give("widened", lk_own(ctx, json_parse(ctx, wide)));
    JS_FreeValue(ctx, wide);
    items = JS_VALUE_GET_OBJ(lk_decode(js("widened")))->u.array.u.values;
    CHECK(!JS_VALUE_GET_STRING(items[0])->is_wide_char);
    CHECK(JS_VALUE_GET_STRING(items[1])->is_wide_char);
}

static void reads_lines(void)
{
    give("JSONL", lk_jsonl_object(ctx));
    IS("Object.prototype.toString.call(JSONL) + Reflect.ownKeys(JSONL).length + Object.keys(JSONL).join() + JSONL.parse.length + JSONL.parseChunk.name",
        "[object JSONL]3parse,parseChunk1parseChunk");
    js("globalThis.bytes = text => { const out = []; for (const c of text) { const p = c.codePointAt(0); if (p < 0x80) out.push(p); else if (p < 0x800) out.push(0xc0 | p >> 6, 0x80 | p & 63); else if (p < 0x10000) out.push(0xe0 | p >> 12, 0x80 | p >> 6 & 63, 0x80 | p & 63); else out.push(0xf0 | p >> 18, 0x80 | p >> 12 & 63, 0x80 | p >> 6 & 63, 0x80 | p & 63) } return new Uint8Array(out) }");
    js("globalThis.chunk = (input, ...offsets) => { const r = JSONL.parseChunk(input, ...offsets); return JSON.stringify(r.values) + r.read + (r.done ? 'D' : r.error ? r.error.name[0] : 'M') }");
    js("globalThis.both = text => { const a = chunk(text), b = chunk(bytes(text)); return a === b ? a : a + ' but ' + b }");
    IS("both('')", "[]0D");
    IS("both('  \\n\\n')", "[]0D");
    IS("both('1\\n{\"a\":[2]}\\n\"c\"\\n')", "[1,{\"a\":[2]},\"c\"]15D");
    IS("both('  {\"a\":1}  \\r\\n')", "[{\"a\":1}]9D");
    IS("both('[\\n1,\\n2\\n]\\n3')", "[[1,2],3]10D");
    IS("['1 2', '1\\t2', '1\\r2', '{}{}', '1,2', '01', 'truefalse', '1//'].map(t => both(t).at(-1)).join('')", "SSSSSSSS");
    IS("['1e', '1e+', '1.5e', '-0x'].map(both).join(' ')", "[1]1S [1]1S [1.5]3S [0]2S");
    IS("['tru', 'trux', 'x', '-', '1.', '[1.', '[1e', '[1,', '[1,]', '{\"a\" 1', '{\"a\":1,}', '{', '[\\\"a', '\\\"\\\\', '\\\"\\\\u1234', '[1 2', '}', '.', '$'].filter(t => both(t) !== '[]0M').join()", "");
    IS("['tru\\n', 'x ', '[1,] ', '[1,]\\n', '{\"a\" 1\\n', '-x', '1.}', '[1e]', '[1 2]', '@', \"'a'\", '.5', '+1', '2.e3', '\\\"\\\\q', '\\\"\\\\u12', '\\\"a\\n', '\\f1', '\\ufeff1'].filter(t => chunk(t) !== '[]0S').join()", "");
    IS("both('[1]\\n]')", "[[1]]3M");
    IS("both('[1]\\n]\\n')", "[[1]]3S");
    IS("both('1\\n{\"a\":')", "[1]1M");
    IS("chunk('1\\n2\\n3\\n', 2) + chunk('1\\n2\\n3\\n', 0, 3) + chunk('1\\n2\\n', 4, 2) + chunk('1\\n2', '2') + chunk('1\\n2\\n', NaN, -1)", "[2,3]5D[1,2]3D[]2D[1,2]3D[1,2]3D");
    IS("chunk(bytes('1\\n2\\n3\\n'), 1.5, 3.9) + chunk(bytes('1\\n2\\n'), Infinity, -1)", "[2]3D[]4D");
    IS("chunk('{\"é\":\"🎉\"}\\n\"漢\"')", "[{\"é\":\"🎉\"},\"漢\"]14D");
    IS("chunk(bytes('{\"é\":\"🎉\"}\\n\"漢\"'))", "[{\"é\":\"🎉\"},\"漢\"]19D");
    IS("chunk(new Uint8Array([0x22, 0xff, 0x22]))", "[\"\ufffd\"]5D");
    IS("chunk(bytes('\\ufeff1\\n2')) + chunk(bytes('x\\ufeff1'), 1)", "[1,2]6D[]1S");
    IS("chunk(new Uint16Array(new Uint8Array([49, 10, 50, 32]).buffer)) + chunk(123) + chunk({ toString: () => '[1]' })", "[1,2]3D[123]3D[[1]]3D");
    IS("chunk(new DataView(new ArrayBuffer(1))) + chunk(new ArrayBuffer(1))", "[]0S[]0S");
    IS("JSON.stringify(JSONL.parse('1\\n2\\nx\\n4')) + JSON.stringify(JSONL.parse('{')) + JSON.stringify(JSONL.parse(bytes('\"é')))", "[1,2][][]");
    CHECK(js("JSONL.parse(bytes('é\\n'))") == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    CHECK(js("JSONL.parse('x\\n1')") == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    IS("['parse', 'parseChunk'].map(k => [undefined, null, Symbol()].map(v => { try { JSONL[k](v) } catch (e) { return e.name } }).join()).join()", "TypeError,TypeError,TypeError,TypeError,TypeError,TypeError");
    IS("(() => { const a = new Uint8Array(2); a.buffer.transfer(); try { JSONL.parse(a) } catch (e) { return e.message } })()", "ArrayBuffer is detached");
    IS("['01', '-012', '00'].map(both).join(' ') + JSONL.parseChunk('[01').error", "[0]1S [0]2S [0]1Snull");
    IS("Object.keys(JSONL.parseChunk('1')).join() + JSONL.parseChunk('1').error", "values,read,done,errornull");
    IS("JSON.stringify(JSONL.parse('{\"a\":1,\"b\":2}\\n'.repeat(3) + '{\"b\":1,\"b\":2,\"0\":3,\"__proto__\":4}'))",
        "[{\"a\":1,\"b\":2},{\"a\":1,\"b\":2},{\"a\":1,\"b\":2},{\"0\":3,\"b\":2,\"__proto__\":4}]");
    IS("JSONL.parse('[\"0123456789012345678901234567890123456789\",{\"é\":[]}]\\n'.repeat(2000)).length", "2000");
    IS("(() => { const d = " LINE_DEPTH ", r = JSONL.parseChunk('['.repeat(d) + ']'.repeat(d) + ']'); return r.values.length + ',' + (r.read - 2 * d) + ',' + r.error.name })()", "1,0,SyntaxError");

    js("globalThis.batched = text => { const a = JSONL.parseChunk(text), b = JSONL.parseChunk(bytes(text)), e = bytes(text.slice(0, a.read)).length; return JSON.stringify(a.values) === JSON.stringify(b.values) && a.done === b.done && !a.error === !b.error && b.read === e ? a.values.length + (a.done ? 'D' : a.error ? 'S' : 'M') : 'bytes differ: ' + [a.values.length, a.done, !!a.error, a.read, '/', b.values.length, b.done, !!b.error, b.read, e].join(' ') }");
    js("globalThis.ascii = ('{\"a\":1,\"b\":[true,\"' + 'c'.repeat(500) + '\"]}\\n').repeat(80); globalThis.other = ('{\"é\":\"' + '漢🎉'.repeat(100) + '\",\"b\":[1]}\\n').repeat(80)");
    js("globalThis.long = (word, n) => '{\"a\":[\\n' + ('{\"' + word + '\":[\\n{},\\n\"' + word.repeat(300) + '\"],\\n\"n\":[[1,\\n2]]},\\n').repeat(n) + '{}]}'");
    IS("[ascii, other].map(t => [batched(t), batched(t + '  \\n \\n'), batched(t.repeat(3))].join()).join()", "80D,80D,240D,80D,80D,240D");
    IS("['x', 'é🎉'].map(w => batched(long(w, 80)) + batched('1\\n' + long(w, 80) + '\\n2\\n' + long(w, 30) + '\\n3')).join()", "1D5D,1D5D");
    IS("['x', 'é🎉'].map(w => batched('\"' + w + '\"\\n' + long(w, 50).slice(0, -2)) + batched(long(w, 50).slice(0, -2))).join()", "1M0M,1M0M");
    IS("[ascii, other].map(t => [batched(t + 'x\\n' + t), batched(t + '1 2\\n' + t), batched(t + '[1,}\\n' + t), batched(t + '{\"a\":[1,\\n')].join()).join()",
        "80S,81S,80S,80M,80S,81S,80S,80M");
    IS("['x', 'é🎉'].map(w => batched(long(w, 50).slice(0, -2) + ',}\\n' + ascii)).join()", "0S,0S");
    IS("(() => { const out = new Set(); for (const c of ['é', '漢', '🎉']) for (let pad = 16370; pad < 16390; pad++) out.add(batched('\"' + 'a'.repeat(pad) + '\"\\n[\"' + c.repeat(5) + '\",\\n\"' + c.repeat(20) + '\"]\\n\"' + c + '\"\\n')); return [...out].join() })()", "3D");
    IS("(() => { const input = new Uint8Array([...bytes('\"'), 0xff, 0xe2, 0x82, ...bytes('\"\\n' + other)]), r = JSONL.parseChunk(input); return [r.values.length, r.values[0] === '\\ufffd\\ufffd', r.read - input.length, r.done].join() })()", "81,true,2,true");
    IS("(() => { const r = JSONL.parseChunk(new Uint8Array([...bytes('\"'), 0xff, ...bytes('\"\\n[\\n' + '1,\\n'.repeat(20000) + '1')])); return [r.values.length, r.read, r.done, r.error].join() })()", "1,5,false,");

    CHECK(js("globalThis.big = new Uint8Array(4 << 20).fill(10); big.set(bytes('x é\\n'))") != LK_EMPTY);
    JS_RunGC(rt);
    JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + (1 << 20));
    LkValue parsed = js("JSONL.parse(big)");
    JS_SetMemoryLimit(rt, 0);
    CHECK(parsed == LK_EMPTY);
    CHECK(threw("SyntaxError"));
}

RUN_TESTS({ "prepare", prepare },
    { "replaces the functions of the realm", replaces_the_functions_of_the_realm },
    { "parses as the engine does", parses_as_the_engine_does },
    { "finds the same mistakes", finds_the_same_mistakes },
    { "mistakes have the words of Bun", mistakes_have_the_words_of_bun },
    { "JSON.rawJSON refuses in the words of Bun", raw_json_refuses_in_the_words_of_bun },
    { "reads numbers exactly", reads_numbers_exactly },
    { "gives objects that work on", gives_objects_that_work_on },
    { "leaves the collector as it was", leaves_the_collector_as_it_was },
    { "fails cleanly without memory", fails_cleanly_without_memory },
    { "keeps only the last value of a key", keeps_only_the_last_value_of_a_key },
    { "hands a reviver to the engine", hands_a_reviver_to_the_engine },
    { "reads text of Rust", reads_text_of_rust },
    { "writes as the engine does", writes_as_the_engine_does },
    { "writes numbers as the engine does", writes_numbers_as_the_engine_does },
    { "writes every character", writes_every_character },
    { "remembers the names of a layout", remembers_the_names_of_a_layout },
    { "remembers layouts between documents", remembers_layouts_between_documents },
    { "reads lines", reads_lines },
    { "keeps the width of long values", keeps_the_width_of_long_values })

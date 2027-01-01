/// Every operator on every pair of a table of awkward values. Each value is made anew for each pair, and each conversion of an object writes down that it ran, with its hint, so an answer is the
/// value or the error with its text, and the order of the conversions. `print` gets one line for each case. If there is a function `borrowed(operator, left, right)`, it is asked too and has to say the same;
/// `count(value)` then says how often a value is held, and `collect()` frees dead rings: one that is freed in the middle of a case
/// can hold the same constant, so a count that differs is looked at once more behind a collection.

let trace = [];
const say = text => { trace.push(text); };
const spy = (name, valueOf, toString) => ({ name, valueOf() { say(name + ".valueOf"); return valueOf(); }, toString() { say(name + ".toString"); return toString ? toString() : name; } });
const hinted = (name, answer) => ({ name, [Symbol.toPrimitive](hint) { say(name + ":" + hint); return answer(hint); } });
const long = "abcdefghij".repeat(30);
const rope = (left, right) => { let text = left.repeat(9000); text += right.repeat(9000); return text; };
const shared = { list: [] };
const symbol = Symbol("known");

const table = {
    zero: () => 0, minusZero: () => -0, one: () => 1, minusOne: () => -1, two: () => 2, shift33: () => 33, intMax: () => 2147483647, intMin: () => -2147483648, intPast: () => 2147483648,
    half: () => 0.5, minusHalf: () => -1.5, nan: () => NaN, infinity: () => Infinity, minusInfinity: () => -Infinity, safe: () => 9007199254740991, big: () => 1.7976931348623157e308, small: () => 5e-324,
    empty: () => "", space: () => " \n", text1: () => "1", textMinusZero: () => "-0", textHex: () => "0x1F", textBigint: () => "9223372036854775808", textN: () => "1n", letters: () => "abc", wide: () => "\u0131\u{1f600}",
    long: () => long, rope: () => rope("ab", "c"), ropeWide: () => rope("ab", "\u0131"), manyDigits: () => "7".repeat(400), minusDigits: () => "-" + "7".repeat(400),
    zeroN: () => 0n, oneN: () => 1n, minusOneN: () => -1n, thirtyN: () => 30n, shortMax: () => 9223372036854775807n, shortMin: () => -9223372036854775808n, past: () => 9223372036854775808n,
    wideN: () => 123456789012345678901234567890n, minusWideN: () => -(2n ** 130n), limb: () => 4294967296n,
    yes: () => true, no: () => false, nothing: () => null, missing: () => undefined, symbol: () => symbol, otherSymbol: () => Symbol("other"),
    object: () => ({}), list: () => [], list1: () => [5], list2: () => [1, 2], func: () => { function f() {} f.prototype; return f; }, date: () => new Date(86400000), bare: () => Object.create(null), boxed: () => Object(7n), regexp: () => /a/g,
    sameList: () => shared.list,
    number: name => spy(name, () => 7), textual: name => spy(name, () => "9"), bigint: name => spy(name, () => 11n), wideBigint: name => spy(name, () => 2n ** 70n), symbolic: name => spy(name, () => symbol),
    throws: name => spy(name, () => { throw new RangeError(name + " says no"); }), throwsText: name => spy(name, () => ({}), () => { throw new EvalError(name + " has no text"); }),
    neither: name => spy(name, () => ({}), () => ({})), byText: name => spy(name, () => ({}), () => "12"),
    counts: name => { let turn = 0; return spy(name, () => ++turn * 3); },
    hinted: name => hinted(name, hint => hint === "number" ? 4 : hint === "string" ? "key" : "none"), hintedObject: name => hinted(name, () => ({})), hintedThrow: name => hinted(name, hint => { throw hint; }),
    hintedRope: name => hinted(name, () => rope("q", "r")),
    changes: (name, pair) => spy(name, () => { for (const other of pair) if (typeof other === "object" && other !== null && other.name !== name) { try { other.valueOf = () => { say(other.name + ".changed"); return 100; }; other[0] = "new"; } catch (e) { say("fixed"); } } return 3; }),
    drops: (name, pair) => spy(name, () => { if (typeof collect === "function") collect(); else if (typeof gc === "function") gc(); return "dropped"; }),
    proxy: name => new Proxy({}, { get(target, key) { say(name + ".get " + String(key)); return key === "valueOf" ? () => 21 : undefined; }, has(target, key) { say(name + ".has " + String(key)); return true; }, deleteProperty(target, key) { say(name + ".delete " + String(key)); return key !== "1"; } }),
    matcher: name => ({ get [Symbol.hasInstance]() { say(name + ".hasInstance"); return () => { say(name + ".asked"); return 1; }; } }),
    frozen: () => Object.freeze({ 1: 1, abc: 2 }), klass: () => class K {}, arrow: () => () => 1,
};

const two = {
    "+": (a, b) => a + b, "-": (a, b) => a - b, "*": (a, b) => a * b, "/": (a, b) => a / b, "%": (a, b) => a % b, "**": (a, b) => a ** b,
    "&": (a, b) => a & b, "|": (a, b) => a | b, "^": (a, b) => a ^ b, "<<": (a, b) => a << b, ">>": (a, b) => a >> b, ">>>": (a, b) => a >>> b,
    "<": (a, b) => a < b, "<=": (a, b) => a <= b, ">": (a, b) => a > b, ">=": (a, b) => a >= b, "==": (a, b) => a == b, "!=": (a, b) => a != b, "===": (a, b) => a === b, "!==": (a, b) => a !== b,
    in: (a, b) => a in b, instanceof: (a, b) => a instanceof b, delete: (a, b) => delete a[b],
};
const one = {
    "u-": a => -a, "u+": a => +a, "~": a => ~a, "++": a => { a++; return a; }, "--": a => { a--; return a; }, "p++": a => a++, "p--": a => a--, typeof: a => typeof a,
};
const postfix = { "p++": a => [a++, a], "p--": a => [a--, a] };
const only = {
    "+=captured": (a, b) => { let sum = a, first = a; const add = () => { sum += b; }; add(); const kept = first; add(); return [sum, kept]; },
    "+=local": (a, b) => { let sum = a; const first = sum; sum += b; sum += b; return [sum, first]; },
    "+=field": (a, b) => { const o = { sum: a }; o.sum += b; o.sum += b; return [o.sum, a]; },
    "strict delete": (a, b) => { "use strict"; return delete a[b]; },
    "loses": (a, b) => { let x = { valueOf() { x = null; return 5; } }, y = { valueOf() { y = null; return b; } }; return [x * a, y == a, x, y]; },
    "+order": (a, b) => { let x = a; return x + (x = b, x) + x; },
};

const hash = text => { let h = 0; for (let i = 0; i < text.length; i++) h = Math.imul(h, 31) + text.charCodeAt(i) | 0; return h; };
const show = value => {
    switch (typeof value) {
    case "number": return Object.is(value, -0) ? "-0" : String(value);
    case "bigint": { const text = value.toString(16); return text.length > 80 ? `${text.length}:${hash(text)}n` : text + "n"; }
    case "string": return value.length > 60 ? `"${value.length}:${hash(value)}"` : JSON.stringify(value);
    case "object": if (Array.isArray(value)) return "[" + value.map(show).join() + "]"; return value === null ? "null" : "object " + String(value.name);
    case "function": return "function";
    default: return String(value);
    }
};
const answer = (run, shown = show) => {
    trace = [];
    let text;
    try { text = shown(run()); } catch (e) { text = e instanceof Error ? `${e.name}: ${e.message}` : "threw " + show(e); }
    return trace.length ? text + " after " + trace.join() : text;
};

/// These texts quote the operand as the running script writes it, and here that is the call of `borrowed`.
const unquoted = text => text.replace(/^TypeError: [^]* is not (an [Oo]bject|a function)\.? \(evaluating '[^]*?'\)/, "TypeError: that is not $1.");

/// Short texts are shared with the constants of this file, and `changes` lets the other side be held by a function more: how often those are held says nothing.
const held = value => typeof value === "string" && value.length < 15 ? 0 : count(value);

/// The interpreter and `borrowed` run the same code, so a mistake of both would go unseen. `known` holds the sums of all answers of the engine from before that code was cut in two, one for each value on the
/// left, made with `TZ=UTC qjs --std --script operator_values.js | grep "^sum "` of that engine. The last digits of a power are those of the system's library, so they are left out.
let sum = 0;
const add = (op, line) => { sum = Math.imul(sum, 33) + hash(op === "**" ? line.replace(/ = (-?\d+(?:\.\d+)?(?:e[+-]\d+)?)( |$)/, (_, number, end) => " = " + Number(number).toPrecision(12) + end) : line) | 0; };
const finish = name => {
    print(`sum ${name} ${sum}`);
    if (typeof known === "string" && !known.includes(`sum ${name} ${sum}\n`)) { failed++; print(`WRONG ${name}: the answers are not those of before`); }
    sum = 0;
};

let cases = 0, failed = 0;
const skip = (op, a, b) => op === "**" && /^(wideN|minusWideN|past|shortMax|shortMin|limb|wideBigint)$/.test(b) && !/^(zeroN|oneN|minusOneN)$/.test(a);
const report = (label, op, ways, make) => {
    const said = answer(() => { const pair = make(); return ways(...pair); });
    cases++;
    print(label + " = " + said);
    add(op, label + " = " + said);
    if (typeof borrowed !== "function" || (op in only && op !== "strict delete"))
        return;
    const expected = op in postfix ? answer(() => postfix[op](make()[0])) : said;
    let before, behind;
    const ask = collected => answer(() => {
        const pair = make(), left = pair[0], right = pair[1];
        if (collected) collect();
        before = [held(left), held(right)];
        try { return show(borrowed(op, left, right)); } finally {
            if (collected) collect();
            behind = [held(left), held(right)];
        }
    }, text => text);
    const differs = () => !label.includes("changes") && (before[0] !== behind[0] || before[1] !== behind[1]);
    const check = result => {
        if (unquoted(result) !== unquoted(expected)) { failed++; print(`WRONG ${label}: borrowed says ${result}`); }
    };
    check(ask(false));
    if (differs()) {
        check(ask(true));
        if (differs()) { failed++; print(`WRONG ${label}: held ${before} before and ${behind} behind`); }
    }
};
const names = Object.keys(table);
const make = (a, b) => () => { const pair = []; shared.list = []; pair[0] = table[a]("L", pair); pair[1] = b === undefined ? undefined : table[b]("R", pair); return pair.slice(); };
const part = typeof slice === "object" ? slice : [0, 1];
names.forEach((a, at) => {
    if (at % part[1] !== part[0])
        return;
    for (const op in one)
        report(`${op} ${a}`, op, one[op], make(a));
    for (const b of names)
        for (const ways of [two, only])
            for (const op in ways)
                if (!skip(op, a, b))
                    report(`${a} ${op} ${b}`, op, ways[op], make(a, b));
    for (const op of ["+", "-", "==", "<", "&", ">>>", "in"])
        report(`${a} ${op} itself`, op, two[op], () => { const value = table[a]("L", []); return [value, value]; });
    finish(a);
});

class Marked { #field = 1; #method() {} static field(o) { return #field in o; } static method(o) { return #method in o; } }
if (part[0] === 0) {
    for (const a of [...names, "marked"])
        for (const kind of ["field", "method"])
            report(`#${kind} in ${a}`, "+=local", o => Marked[kind](o), a === "marked" ? () => [new Marked()] : make(a));
    finish("marks");
    if (typeof count === "function") {
        const payload = {};
        const makeLeft = () => ({ payload, valueOf() { return 8; } });
        const baseline = count(payload);
        for (const run of [rhs => makeLeft() - rhs, rhs => makeLeft() & rhs, rhs => makeLeft() >>> rhs, rhs => makeLeft() < rhs]) {
            let during;
            run({ valueOf() { during = count(payload); return 1; } });
            if (during !== baseline) throw new Error("left operand retained during right conversion");
        }
    }
}

if (!cases) throw new Error("empty operator slice");
print(`${cases} cases, ${failed} wrong`);
if (failed) throw new Error("operators differ");

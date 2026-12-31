/// Random programs that write down every evaluation in its order. A program is a tree, so that shrink.ts can make it smaller.
export type Kind = "x" | "o" | "a" | "f" | "s" | "opt" | "pat" | "stmt" | "eval" | "cls" | "t";
export type Node = { k: Kind; p: (string | Node)[] };
const n = (k: Kind, ...p: (string | Node | null | undefined | false)[]): Node => ({ k, p: p.filter(Boolean) as (string | Node)[] });

export function text(node: Node | string): string {
  if (typeof node === "string") return node;
  const inner = node.p.map(text).join("");
  if (node.k === "eval") return JSON.stringify(inner);
  if (node.k === "stmt") return /^\s*(\{|function|class|let|async)/.test(inner) ? `(${inner});` : inner + ";";
  return inner;
}

export const prelude =
  "var out,L=[],F=200;" +
  "function s(v,d){try{if(typeof v=='function')return 'f:'+Object.getOwnPropertyDescriptor(v,'name')?.value;if(typeof v=='symbol')return v.toString();if(typeof v=='string')return v.indexOf('[object ')>=0?'objtext':JSON.stringify(v.slice(0,40));if(typeof v!='object'||v===null)return Object.is(v,-0)?'-0':typeof v=='bigint'?v+'n':String(v);if(d>2)return '..';if(v instanceof Error)return v.message.indexOf('cannot write')>=0?'UNWRITTEN:'+v.message.split('yet: ')[1].split(' ')[0]:v.name;if(v===globalThis)return 'global';if(v.quiet)return 'Q';var r=[],k;for(k of Reflect.ownKeys(v)){var e=Object.getOwnPropertyDescriptor(v,k);if(k!='length'||!Array.isArray(v))r.push((Array.isArray(v)?'':String(k)+':')+('value'in e?s(e.value,(d|0)+1):'get'))}return Array.isArray(v)?'['+r+']':'{'+r+'}'}catch(e){return '?'+e.name}}" +
  "function l(i,v){if(--F<0)throw 'fuel';L.push(i+'='+s(v));return v}" +
  "function P(i){var h={quiet:1,get n(){l(i+'gn');return 3},set n(v){l(i+'sn',v)},get k(){l(i+'gk');return {n:4,m:5}},m:7,f(...r){l(i+'f',r);return this===h?r[0]:'t'},valueOf(){l(i+'v');return 2},toString(){l(i+'t');return 'm'}};return h}" +
  "function I(i,c){return {quiet:1,[Symbol.iterator](){l(i+'it');var j=0;return {quiet:1,next(v){l(i+'nx',v);return j++<c?{value:j,done:false}:{value:9,done:true}},return(v){l(i+'rt',v);return {}}}}}}" +
  "function Y(i,g){try{var r=g.next(1);l(i+'y',r);if(r.done)return r.value;r=g.next(2);l(i+'y',r);if(i%3==0)r=g.return(5);else if(i%3==1)r=g.throw(new RangeError);l(i+'y',r);for(var c=0;!r.done&&c++<5;)r=g.next(c);l(i+'y',r);return r.value}catch(e){l(i+'ye',e)}}" +
  "function T(i,p){l(i+'p');Promise.resolve(p).then(function(v){l(i+'ok',v)},function(e){l(i+'no',e)});return i}" +
  "async function Z(i,g){try{for(var c=0;c<4;c++){var r=await g.next(c);l(i+'z',r);if(r.done)return}r=await g.return(6);l(i+'z',r)}catch(e){l(i+'ze',e)}}" +
  "function G(q){l('tag',q);l('raw',q.raw);return arguments.length}";

type Fn = { async: boolean; gen: boolean; strict: boolean; arrow: boolean; method: boolean; derived: boolean; labels: string[]; loops: string[]; breakable: boolean; loop: boolean; field: boolean; params: boolean };
export type Options = { size?: number; without?: Set<string> };

export function program(seed: number, options: Options = {}): Node {
  let state = seed * 2654435761 + 12345 >>> 0, id = 0, uses = 0, budget = options.size ?? 40;
  const without = options.without ?? new Set<string>();
  const random = () => { state = state + 0x6d2b79f5 >>> 0; let t = Math.imul(state ^ state >>> 15, 1 | state); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296; };
  const r = (m: number) => Math.floor(random() * m), chance = (p: number) => random() < p, pick = <T>(a: T[]): T => a[r(a.length)];
  const fresh = (p: string) => p + ++id;
  let fn: Fn = { async: false, gen: false, strict: false, arrow: false, method: false, derived: false, labels: [], loops: [], breakable: false, loop: false, field: false, params: false };
  let privates: string[] = [];
  const inFn = <T>(change: Partial<Fn>, body: () => T): T => { const old = fn; fn = { ...fn, labels: [], loops: [], breakable: false, loop: false, field: false, params: false, ...change }; try { return body(); } finally { fn = old; } };
  const list = <T>(count: number, make: (i: number) => T): T[] => Array.from({ length: count }, (_, i) => make(i));
  const choose = (table: [number, string, () => Node][]): Node => {
    const rows = table.filter(row => row[0] > 0 && !without.has(row[1]));
    let at = random() * rows.reduce((sum, row) => sum + row[0], 0);
    for (const row of rows) if ((at -= row[0]) < 0) { uses++; return row[2](); }
    return rows[0][2]();
  };
  const small = () => --budget < 0 || fnDepth > 5;
  let fnDepth = 0;
  const deep = <T>(body: () => T): T => { fnDepth++; try { return body(); } finally { fnDepth--; } };
  const paren = (e: Node): Node => /^[\w$.]+$|^l\([^()]*\)$/.test(text(e)) ? e : n("t", "(", e, ")");
  const anyVar = () => pick(["x", "y", "z", "w"]);
  const key = () => pick(["n", "m", "k", "q"]);

  const leaf = (): Node => n("x", pick(["1", "0", "2", "-1", "'s'", "''", "null", "undefined", "true", "false", "1.5", "NaN", "10n", "`t`", "-0", anyVar(), anyVar(), anyVar(), "this" + (fn.derived ? ".q" : "")]));
  const L = (e: Node): Node => n("x", `l(${++id},`, e, ")");
  const X = (): Node => deep(() => small() ? (chance(0.5) ? L(leaf()) : leaf()) : choose([
    [6, "leaf", leaf], [8, "log", () => L(X())],
    [5, "binary", () => n("x", paren(X()), " " + pick(["+", "-", "*", "/", "%", "<", ">", "<=", ">=", "==", "!=", "===", "!==", "&", "|", "^", "<<", ">>", ">>>"]) + " ", paren(X()))],
    [1, "power", () => n("x", "(", X(), ") ** ", pick(["2", "0", "(-1)", "y"]))],
    [2, "in", () => n("x", paren(X()), " in ", paren(O()))], [1, "instanceof", () => n("x", paren(X()), " instanceof ", paren(Fun()))],
    [4, "logical", () => { const op = pick([" && ", " || ", " ?? "]); return n("x", "(", X(), ")" + op + "(", X(), ")", chance(0.3) && n("opt", op + "(", X(), ")")); }],
    [3, "choice", () => n("x", paren(X()), " ? ", X(), " : ", X())],
    [2, "comma", () => n("x", "(", X(), ", ", X(), ")")],
    [3, "unary", () => n("x", pick(["!", "- ", "+ ", "~", "void ", "typeof "]), paren(X()))],
    [6, "assign", () => n("x", target("x"), " = ", X())],
    [2, "assign-object", () => n("x", pick(["o", "p"]), " = ", O())],
    [4, "compound", () => n("x", target("x"), pick([" += ", " -= ", " *= ", " |= ", " >>>= ", " %= "]), X())], [1, "power-assign", () => n("x", target("x"), " **= ", pick(["2", "0.5", "y"]))],
    [4, "logical-assign", () => n("x", target("x"), pick([" &&= ", " ||= ", " ??= "]), X())],
    [4, "update", () => { const op = pick(["++", "--"]); const t = target("x"); return chance(0.5) ? n("x", op, t) : n("x", t, op); }],
    [4, "destructuring", () => chance(0.5) ? n("x", "(", objectPattern(false), " = ", O(), ")") : n("x", arrayPattern(false), " = ", A())],
    [4, "member", () => member()], [4, "optional", optional], [5, "call", call],
    [2, "delete", () => n("x", "delete ", chance(0.8) ? member() : optional())],
    [2, "template", () => n("x", "`a${", X(), "}b${", X(), "}`")], [1, "tagged", () => n("x", "G`a${", X(), "}\\n${", X(), "}`")],
    [2, "eval", evalCall], [1, "new", () => n("x", "new ", paren(Fun()), args())],
    [2, "yield", () => fn.gen && !fn.params ? n("x", "(yield ", X(), ")") : leaf()], [1, "yield*", () => fn.gen && !fn.params ? n("x", "(yield* ", A(), ")") : leaf()],
    [3, "await", () => fn.async && !fn.params ? n("x", "(await ", X(), ")") : leaf()],
    [2, "generator", () => n("x", `Y(${++id}, `, functionText("gen"), "())")], [2, "async", () => n("x", `T(${++id}, `, functionText("async"), "())")], [1, "async-gen", () => n("x", `Z(${++id}, `, functionText("async-gen"), "())")],
    [1, "arguments", () => fn.field ? leaf() : n("x", pick(["arguments.length", "arguments[0]", "[...arguments]", "arguments[0] = 3"]))],
    [1, "new.target", () => !fn.arrow && !fn.field ? n("x", "typeof new.target") : leaf()],
    [3, "private", () => privates.length ? privateUse() : leaf()],
    [2, "super", () => fn.method ? n("x", pick(["super.toString", "super.n", "super[l(1,'n')]", "super.n = 4", "super.n++", "(super.n ??= 5)", "super.q?.(1)", "super.valueOf()"])) : leaf()],
    [1, "sequence-object", () => O()], [1, "sequence-list", () => A()], [1, "sequence-function", () => Fun()],
  ]));
  const O = (): Node => deep(() => small() ? n("o", pick(["o", "p", "{n: 1}"])) : choose([
    [5, "object-name", () => n("o", pick(["o", "p"]))], [2, "log", () => n("o", `P(${++id})`)],
    [7, "literal", () => n("o", "{", ...list(r(4), () => n("opt", property(), ", ")), "}")],
    [1, "literal-log", () => n("o", `l(${++id}, `, O(), ")")], [1, "literal-choice", () => n("o", "(", X(), " ? ", O(), " : ", O(), ")")],
    [1, "class-object", () => n("o", "new (", classText(), ")", args())], [1, "comma", () => n("o", "(", X(), ", ", O(), ")")],
    [1, "assign-object", () => n("o", "(", pick(["o", "p", "o.k", "p[l(2, 'k')]"]), " = ", O(), ")")],
  ]));
  const property = (): Node => choose([
    [4, "property", () => n("t", key(), ": ", X())], [2, "computed-property", () => n("t", "[", X(), "]: ", X())], [2, "shorthand", () => n("t", anyVar())],
    [2, "object-spread", () => n("t", "...", paren(O()))], [1, "anonymous", () => n("t", key(), ": ", functionText())],
    [1, "accessor", () => n("t", "get ", key(), "() ", body({ method: true, arrow: false }))], [1, "accessor", () => n("t", "set ", key(), "(x) ", body({ method: true, arrow: false }))],
    [2, "method", () => { const c = computed(); return n("t", ...c, "(", params(), ") ", body({ method: true, arrow: false })); }],
    [1, "proto", () => n("t", "k: 0, 'x y': ", X(), ", 3: ", X())],
  ]);
  const computed = (): (string | Node)[] => chance(0.3) ? ["[", X(), "]"] : [pick([key(), "f", "3", "'x y'"])];
  const A = (): Node => deep(() => small() ? n("a", pick(["a", "b", "[1]"])) : choose([
    [4, "list-name", () => n("a", pick(["a", "b"]))], [3, "iterable", () => n("a", `I(${++id}, ${r(4)})`)], [1, "text-list", () => n("a", "'ab'")],
    [6, "list", () => n("a", "[", ...list(r(4), () => n("opt", chance(0.25) ? n("t", "...", A()) : chance(0.1) ? "" : X(), ", ")), "]")],
    [1, "generator-list", () => n("a", functionText("gen"), "()")], [1, "comma", () => n("a", "(", X(), ", ", A(), ")")],
  ]));
  const Fun = (): Node => deep(() => small() ? n("f", pick(["f", "g"])) : choose([
    [3, "function-name", () => n("f", pick(["f", "g"]))], [4, "function", () => functionText()], [2, "class", classText], [1, "assign-function", () => n("f", "(f = ", functionText(), ")")],
  ]));
  const args = (): Node => n("t", "(", ...list(r(3), () => n("opt", chance(0.2) ? n("t", "...", A()) : X(), ", ")), ")");
  const call = (): Node => choose([
    [4, "call", () => n("x", paren(Fun()), args())], [3, "call-method", () => n("x", paren(O()), "." + pick(["f", "valueOf", "toString"]), args())],
    [1, "call-computed", () => n("x", paren(O()), "[(", X(), ", 'valueOf')]", args())], [2, "call-list", () => n("x", paren(A()), "[Symbol.iterator]().next()")],
    [1, "call-bound", () => n("x", paren(Fun()), pick([".call", ".apply"]), "(", X(), ", ", A(), ")")],
  ]);
  const member = (): Node => chance(0.7) ? n("x", paren(O()), "." + key()) : n("x", paren(O()), "[", X(), "]");
  const optional = (): Node => n("x", paren(chance(0.7) ? O() : X()), ...list(1 + r(3), () => n("opt", ...pick<() => (string | Node)[]>([() => ["?." + key()], () => ["?.[", X(), "]"], () => ["?.f?.", args()], () => ["." + key()], () => ["?.valueOf", args()], () => ["?.k.n"]])())));
  const target = (_: string): Node => chance(0.5) ? n("t", anyVar()) : privates.length && chance(0.3) ? n("t", "this." + pick(privates)) : member();
  const privateUse = (): Node => { const p = pick(privates); return n("x", ...pick<() => (string | Node)[]>([() => ["this." + p], () => ["this." + p + " = ", X()], () => ["this." + p + pick(["++", " += 2", " ??= 4", " &&= 3"])], () => ["(" + p + " in ", O(), ")"], () => ["this?." + p + pick(["", "?.n", "?.(1)"])], () => ["[this." + p + "] = ", A()], () => ["({n: this." + p + "} = ", O(), ")"], () => [paren(O()), "." + p]])()); };
  const evalCall = (): Node => { const saved = fn; const e = inFn({ ...saved, labels: [], loops: [], breakable: false, loop: false, async: false, gen: false }, () => n("x", "eval(", n("eval", ...list(1 + r(2), S)), ")")); return e; };

  const binding = (declare: boolean): Node => declare ? n("t", anyVar()) : target("x");
  const fallback = (): Node => n("opt", " = ", X());
  const element = (declare: boolean): Node => chance(0.2) ? n("t", chance(0.5) ? objectPattern(declare) : arrayPattern(declare), " = ", chance(0.5) ? O() : A()) : n("t", binding(declare), chance(0.5) && fallback());
  let pool: string[] = [];
  const objectPattern = (declare: boolean): Node => n("pat", "{", ...list(1 + r(3), () => n("opt", ...pick<() => (string | Node)[]>([() => declare ? [key(), ": ", element(true)] : [key(), ": ", element(false)], () => ["[", X(), "]: ", element(declare)], () => declare ? [key(), ": ", element(true)] : [anyVar(), chance(0.5) && fallback()].filter(Boolean) as Node[]])(), ", ")), chance(0.3) && n("opt", "...", declare ? anyVar() : target("x")), "}");
  const arrayPattern = (declare: boolean): Node => n("pat", "[", ...list(1 + r(3), () => n("opt", chance(0.15) ? "" : element(declare), ", ")), chance(0.3) && n("opt", "...", chance(0.7) ? binding(declare) : arrayPattern(declare)), "]");
  const unique = (make: () => Node): Node => { for (let i = 0; i < 8; i++) { const before = id, p = make(); const names = [...text(p).replace(/l\(\d+/g, "").matchAll(/[\[ :.,{]([xyzw])(?=[,\]} =])/g)].map(m => m[1]); if (new Set(names).size === names.length) return p; id = Math.max(id, before); } return n("pat", "[x]"); };
  const params = (): Node => inFn({ ...fn, params: true }, () => { const names = ["x", "y", "z"].slice(0, r(4)); return n("opt", ...names.map((name, i) => n("opt", chance(0.25) ? n("t", name, " = ", X()) : chance(0.12) ? n("t", "{n: ", name, " = ", X(), "} = {}") : name, i < names.length - 1 && ", ")), names.length && chance(0.2) ? n("opt", ", ...w") : null); });
  const simple = (p: Node) => /^[\w, ]*$/.test(text(p));
  const body = (change: Partial<Fn>, strict = false): Node => deep(() => inFn(change, () => n("t", "{", strict && "'use strict'; ", `l(${++id}); `, ...list(1 + r(3), S), chance(0.6) && n("opt", "return ", X(), ";"), "}")));
  function functionText(kind?: string): Node {
    return deep(() => {
      kind ??= pick(["plain", "plain", "arrow", "arrow", "short"]);
      const change = { async: kind.startsWith("async"), gen: kind.endsWith("gen") };
      if (kind === "arrow" || kind === "short" || kind === "async" && chance(0.4)) {
        const p = params(), old = { ...change, arrow: true, method: fn.method, derived: fn.derived, field: fn.field };
        return n("f", "(" + (change.async ? "async " : "") + "(", p, ") => ", kind === "short" ? inFn(old, () => n("t", `(l(${++id}), `, X(), ")")) : body(old), ")");
      }
      const name = chance(0.3) ? " " + pick(["f", "h", "x"]) : "";
      const p = inFn({ ...change, method: false, derived: false }, params);
      return n("f", "(", change.async && "async ", "function", change.gen && "*", name, "(", p, ") ", body({ ...change, arrow: false, method: false, derived: false }, simple(p) && chance(0.15)), ")");
    });
  }
  function classText(): Node {
    return deep(() => {
      const derived = chance(0.4), old = privates, mine = list(r(3), () => fresh("#p"));
      const heritage = derived ? pick([() => n("t", " extends (class {constructor(q) { l(0, q); this.m = 6 } get n() { return l(9, 8) } static q = 2})"), () => n("t", " extends (", X(), ", Object)"), () => n("t", " extends Array")])() : null;
      privates = [...old, ...mine];
      try {
        const field = (): Node => inFn({ field: true, method: true, arrow: false }, X);
        const kinds = mine.map(name => pick([() => n("t", chance(0.3) && "static ", name, " = ", field(), "; "), () => n("t", name, "; "), () => n("t", name, "(x) ", body({ method: true, arrow: false }), " "), () => n("t", "get ", name, "() ", body({ method: true, arrow: false }), " ")])());
        const element = (): Node => n("opt", choose([
          [3, "field", () => n("t", chance(0.3) && "static ", ...computed(), " = ", field(), "; ")], [1, "field-empty", () => n("t", key(), "; ")],
          [3, "class-method", () => n("t", chance(0.3) && "static ", ...computed(), "(", params(), ") ", body({ method: true, arrow: false }), " ")],
          [1, "class-accessor", () => n("t", chance(0.3) && "static ", "get ", ...computed(), "() ", body({ method: true, arrow: false }), " ")],
          [2, "static-block", () => n("t", "static ", inFn({ field: true, method: true, arrow: false }, () => n("t", "{", S(), "}")), " ")],
        ]));
        const constructor = chance(0.4) ? n("opt", "constructor(x) {", ...(derived ? [chance(0.3) && inFn({ derived: true, method: true }, S), "super(", inFn({ derived: true }, () => L(leaf())), ");"] : []), S(), "} ") : null;
        return n("cls", "(class ", chance(0.4) && "C ", heritage, "{", ...kinds, constructor, ...list(1 + r(3), element), "})");
      } finally { privates = old; }
    });
  }

  const block = (): Node => n("t", "{", ...list(1 + r(3), S), "}");
  const loopBody = (label?: string): Node => { const old = fn; fn = { ...fn, loop: true, breakable: true, loops: label ? [...fn.loops, label] : fn.loops, labels: label ? [...fn.labels, label] : fn.labels }; try { return n("t", `{l(${++id}); `, ...list(1 + r(3), S), chance(0.3) && n("opt", "f = () => ", X(), ";"), "}"); } finally { fn = old; } };
  const S = (): Node => deep(() => n("s", statement(), " "));
  const statement = (): Node => small() ? n("stmt", L(X())) : choose([
    [7, "expression", () => n("stmt", X())], [5, "log-statement", () => n("stmt", L(X()))],
    [4, "if", () => n("t", "if (", X(), ") ", block(), chance(0.5) && n("opt", " else ", block()))],
    [3, "for", () => { const c = fresh("i"), label = chance(0.3) ? fresh("L") : undefined, kind = pick(["let", "var"]); return n("t", label && label + ": ", `for (${kind} ${c} = 0`, chance(0.3) && n("opt", ", x = ", X()), "; ", `${c}++ < ${1 + r(3)}`, chance(0.3) && n("opt", " && (", X(), ", true)"), "; ", (chance(0.5) || without.has("bare-for")) && n(without.has("bare-for") ? "x" : "opt", X()), ") ", loopBody(label)); }],
    [2, "while", () => { const c = fresh("i"), label = chance(0.3) ? fresh("L") : undefined; return n("t", `var ${c} = 0; `, label && label + ": ", chance(0.5) ? n("t", `while (${c}++ < 2) `, loopBody(label)) : n("t", "do ", loopBody(label), ` while (${c}++ < 2);`)); }],
    [3, "for-of", () => { const label = chance(0.3) ? fresh("L") : undefined; return n("t", label && label + ": ", "for (", ...head(), " of ", A(), ") ", loopBody(label)); }],
    [2, "for-in", () => n("t", "for (", chance(0.5) ? "let x" : target("x"), " in ", O(), ") ", loopBody())],
    [2, "for-await", () => fn.async ? n("t", "for await (", ...head(), " of ", A(), ") ", loopBody()) : n("stmt", X())],
    [3, "switch", () => { const old = fn; fn = { ...fn, breakable: true }; try { return n("t", "switch (", X(), ") {", ...list(1 + r(4), () => n("opt", chance(0.2) ? n("t", "case ", pick(["1", "'s'", "2", "0"])) : n("t", "case ", X()), ": ", chance(0.7) && S(), chance(0.4) && n("opt", "break; "))), chance(0.5) && n("opt", "default: ", S()), chance(0.4) && n("opt", " case 1: ", S()), "}"); } finally { fn = old; } }],
    [5, "try", () => { const kind = r(3); return n("t", "try ", block(), kind !== 1 && n("t", pick([" catch (e) ", " catch ", " catch ({name: x}) "]), block()), kind !== 0 && n("t", " finally ", block())); }],
    [2, "label", () => { const name = fresh("B"), old = fn; fn = { ...fn, labels: [...fn.labels, name] }; try { return n("t", name + ": ", block()); } finally { fn = old; } }],
    [fn.breakable ? 3 : 0, "break", () => n("t", "if (", X(), ") break;")], [fn.loop ? 3 : 0, "continue", () => n("t", "if (", X(), ") continue;")],
    [fn.labels.length ? 3 : 0, "break-label", () => n("t", "if (", X(), ") ", `break ${pick(fn.labels)};`)], [fn.loops.length ? 3 : 0, "continue-label", () => n("t", "if (", X(), ") ", `continue ${pick(fn.loops)};`)],
    [fn.field && !fn.arrow ? 0 : 2, "return", () => fn.field ? n("stmt", X()) : n("t", "if (", X(), ") return ", X(), ";")], [1, "throw", () => n("t", "if (", X(), ") throw ", X(), ";")],
    [3, "declaration", () => { const kind = pick(without.has("var-pattern") ? ["let", "const"] : ["let", "const", "var"]), inner = [S(), S()]; return n("t", "{", kind + " ", ...(chance(0.5) ? [n("t", anyVar(), " = ", X())] : chance(0.5) ? [unique(() => objectPattern(true)), " = ", O()] : [unique(() => arrayPattern(true)), " = ", A()]), "; ", ...inner, "}"); }],
    [2, "function-declaration", () => { const name = pick(["f", "g"]); return n("t", "{", S(), `function ${name}(`, inFn({ method: false, derived: false, async: false, gen: false, arrow: false }, params), ") ", body({ method: false, derived: false, async: false, gen: false, arrow: false }), " ", S(), "}"); }],
    [2, "class-declaration", () => n("t", "{let c = ", classText(), "; ", `l(${++id}, c); try { l(${++id}, new c(1)); } catch (e) { l(${++id}, e); }`, "}")],
    [2, "with", () => fn.strict || privates.length || fn.field ? n("stmt", X()) : n("t", "with (", O(), ") ", block())],
  ]);
  const head = (): (string | Node)[] => { const kind = pick(["let ", "const ", "var ", ""]); return kind ? [kind, chance(0.6) ? anyVar() : unique(() => chance(0.5) ? objectPattern(true) : arrayPattern(true))] : [chance(0.6) ? target("x") : arrayPattern(false)]; };

  const statements = list(2 + r(4), () => n("s", "try {", S(), `} catch (e) {l(${++id}, e)} `));
  const kind = pick(["function", "function", "arrow", "generator", "async", "eval"]);
  if (kind === "generator" || kind === "async") fn = { ...fn, gen: kind === "generator", async: kind === "async" };
  if (kind === "generator" || kind === "async") statements.push(n("s", "try {", S(), "} catch (e) {l(0, e)} "), n("s", S()));
  const locals = "var x = 1, y = 2, z = 's', w; let o = {n: 1, m: 2, k: {n: 3}}, p = P(0), a = [1, 2, 3], b = [[4, 5], {n: 6}, undefined], f = function (q, ...r) { return l('f', q) }, g = (q, r = 2) => l('g', r); ";
  const end = n("t", "l('end', [x, y, z, w, o, a, b, f, g]);");
  if (kind === "arrow") return n("t", "(function () { return ((...arguments_) => {", locals, ...statements, end, "})(1, 2); }).call({q: 1}, 7);");
  if (kind === "generator") return n("t", "Y(2, (function* () {", locals, ...statements, end, "}).call({q: 1}, 7));");
  if (kind === "async") return n("t", "T(1, (async function () {", locals, ...statements, end, "}).call({q: 1}, 7));");
  return n("t", "(function () {", locals, ...statements, end, "}).call({q: 1}, 7);");
}

export const line = (node: Node | string) => prelude + "try{" + text(node).replaceAll("\n", " ") + "}catch(e){l('top',e)};out={toString(){return L.join(' ')}}";

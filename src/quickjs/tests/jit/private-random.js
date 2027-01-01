/** Random classes with private fields, methods and accessors, read and written by random methods on objects of their own class, of another evaluation of it, of a subclass, of another class, and on strangers. `private-random.js <first number> <count>` prints a line for each program: every engine has to give the same. SHOW=1 prints the program too. jit.c compares the translated programs with the interpreter, and the stock Bun is the judge of both. */
const first = Number(process.argv[2] ?? 1), count = Number(process.argv[3] ?? 20), shows = process.env.SHOW === "1";

const program = seed => {
  let state = seed * 2654435761 >>> 0 || 1;
  const next = () => { state ^= state << 13; state >>>= 0; state ^= state >>> 17; state ^= state << 5; state >>>= 0; return state; };
  const to = n => next() % n, pick = list => list[to(list.length)], maybe = n => to(n) === 0;
  const classes = 2 + to(3), lines = ["const add = (a, b) => { const sum = a + b; return typeof sum === 'string' ? sum.slice(0, 40) : sum; };"];
  const known = [];
  for (let c = 0; c < classes; c++) {
    const own = { fields: [], methods: [], getters: [], setters: [], statics: [] };
    for (const name of ["a", "b", "c", "d", "e"]) if (maybe(2)) own.fields.push(name);
    if (!own.fields.length) own.fields.push("a");
    for (const name of ["m", "n"]) if (maybe(2)) own.methods.push(name);
    if (maybe(2)) own.getters.push("g");
    if (own.getters.length && maybe(2)) own.setters.push("g");
    if (maybe(3)) own.statics.push("s");
    known.push(own);
    const parent = c === 0 ? (maybe(3) ? "Give" : "") : maybe(3) ? "" : maybe(4) ? "Give" : "C" + to(c);
    const field = () => "#" + pick(own.fields);
    const value = depth => {
      switch (to(depth > 2 ? 6 : 16)) {
        case 0: return String(to(100));
        case 1: return "v";
        case 2: return "w";
        case 3: return pick(['"t"', "1.5", "null", "undefined", "true", "-0", "7n"]);
        case 4: return "this." + field();
        case 5: return "o." + field();
        case 6: return `add(${value(depth + 1)}, ${value(depth + 1)})`;
        case 7: return own.methods.length ? `${pick(["this", "o"])}.#${pick(own.methods)}(${value(depth + 1)}, o)` : `(${field()} in o)`;
        case 8: return own.getters.length ? `${pick(["this", "o"])}.#g` : "o?." + field();
        case 9: return `(${field()} in ${pick(["o", "this", "o"])} ? ${value(depth + 1)} : ${value(depth + 1)})`;
        case 10: return own.statics.length ? `C${c}.#s` : "{ k: v }.k";
        case 11: return `(this.${field()} = ${value(depth + 1)})`;
        case 12: return `o.${field()}${pick(["++", "--"])}`;
        case 13: return `(() => ${pick(["this", "o"])}.${field()})()`;
        case 14: return `[o.${field()}, ${value(depth + 1)}].length`;
        default: return `(${value(depth + 1)} === ${value(depth + 1)})`;
      }
    };
    const statement = depth => {
      switch (to(11)) {
        case 0: return `this.${field()} = ${value(0)};`;
        case 1: return `o.${field()} = ${value(0)};`;
        case 2: return `${pick(["this", "o"])}.${field()} ${pick(["??=", "||=", "&&=", "-="])} ${value(1)};`;
        case 3: return `r = ${value(0)};`;
        case 4: return depth > 1 ? "r = w;" : `if (${pick([field() + " in o", "!(" + field() + " in o)", value(1)])}) { ${statement(depth + 1)} } else { ${statement(depth + 1)} }`;
        case 5: return depth > 1 ? "r = v;" : `for (let i = 0; i < ${1 + to(4)}; i++) { ${statement(depth + 1)} }`;
        case 6: return own.setters.length ? `${pick(["this", "o"])}.#g = ${value(1)};` : `[o.${field()}, this.${field()}] = [this.${field()}, v];`;
        case 7: return `o.x${to(4)} = ${to(9)};`;
        case 8: return `delete o.x${to(4)};`;
        case 9: return maybe(6) ? "Object.freeze(o);" : `r = o.x${to(4)};`;
        default: return own.statics.length ? `C${c}.#s = ${value(1)};` : `try { r = o.${field()}; } catch { r = "none"; }`;
      }
    };
    lines.push(`class C${c}${parent && " extends " + parent} {`);
    for (const name of own.fields) lines.push(`  #${name}${maybe(4) ? "" : " = " + pick([to(50), '"f"', "{ n: k }", "[k]", "k", "x => x", "this", "typeof this.x1"])};`);
    if (maybe(2)) lines.push(`  x${to(4)} = ${to(9)};`);
    for (const name of own.methods) lines.push(`  #${name}(v, o) { let w = k, r; if (--fuel < 0) return 0; ${statement(1)} return ${value(1)}; }`);
    for (const name of own.getters) lines.push(`  get #${name}() { const o = this, v = k, w = 1; if (--fuel < 0) return 0; return ${value(2)}; }`);
    for (const name of own.setters) lines.push(`  set #${name}(v) { const o = this, w = 2; if (--fuel < 0) return; this.${field()} = ${value(2)}; }`);
    for (const name of own.statics) lines.push(`  static #${name} = k;`);
    if (parent === "Give") lines.push(`  constructor(o) { super(o); ${maybe(2) ? `this.${field()} = 5;` : ""} }`);
    else if (maybe(3)) lines.push(`  constructor(o) { ${parent ? "super(o);" : ""} ${maybe(2) ? `this.${field()} = 6;` : ""} ${maybe(3) ? `this.x${to(4)} = 1;` : ""} }`);
    for (const name of ["p", "q", "z"]) lines.push(`  ${name}${c}(o, v, w) { let r; ${statement(0)} ${statement(0)} ${maybe(2) ? statement(0) : ""} return ${maybe(2) ? "r" : value(0)}; }`);
    lines.push(`  static t${c}(o, v, w) { return ${field()} in o; }`, "}");
  }
  const all = Array.from({ length: classes }, (_, c) => "C" + c);
  lines.push(`return [${all}];`);
  return { source: lines.join("\n"), classes, makes: 1 + to(3), rounds: 150 + to(150), next };
};

const say = value => {
  switch (typeof value) {
    case "object": return value === null ? "null" : Array.isArray(value) ? "list" + value.length : "object";
    case "function": return "function";
    case "bigint": return value + "n";
    case "string": return value.length > 20 ? "text" + value.length : value;
    default: return Object.is(value, -0) ? "-0" : String(value);
  }
};

for (let number = first; number < first + count; number++) {
  const { source, classes, makes, rounds, next } = program(number);
  if (shows) console.log(source);
  const make = new Function("k", "Give", "box", source.replaceAll("--fuel", "--box.fuel"));
  const box = { fuel: 0 };
  class Give { constructor(o) { return o === undefined ? this : o; } }
  const evaluations = [], objects = [{}, [1], Object.create(null), new Proxy({}, {}), () => 1], makers = [];
  const seen = [];
  let sum = 0;
  const heard = text => { for (let i = 0; i < text.length; i++) sum = sum * 31 + text.charCodeAt(i) >>> 0; };
  for (let i = 0; i < makes; i++) evaluations.push(make(i, Give, box));
  for (let round = 0; round < rounds; round++) {
    if (round % 37 === 36) evaluations[next() % evaluations.length] = make(round, Give, box);
    const c = next() % classes, C = evaluations[next() % evaluations.length][c];
    if (next() % 3 === 0 || round < 6) {
      box.fuel = 50;
      const start = next() % 4 ? {} : objects[next() % objects.length];
      try { const o = new C(start); if (Object(o) === o) { objects.push(o); makers[objects.length - 1] = C; } heard("born"); } catch (e) { heard(e.name); }
      if (objects.length > 24) { const at = 5 + next() % 8; objects.splice(at, 6); makers.length = objects.length + 6; makers.splice(at, 6); }
    }
    const name = ["p", "q", "z"][next() % 3] + c, method = C.prototype[name];
    const own = objects.filter((_, i) => makers[i] === C);
    const any = () => own.length && next() % 5 ? own[next() % own.length] : objects[next() % objects.length];
    const self = any(), v = next() % 9, w = next() % 2 ? "w" : 3;
    for (let k = 0; k < 6; k++) {
      const o = k < 3 ? self : any();
      box.fuel = 50;
      let text;
      try { text = say(method.call(self, o, v, w)); } catch (e) { text = e.name; }
      heard(text);
      if (seen.length < 6) seen.push(text);
      try { text = say(C["t" + c](o)); } catch (e) { text = e.name; }
      heard(text);
    }
  }
  console.log(number + " " + sum + " " + seen.join(" "));
}

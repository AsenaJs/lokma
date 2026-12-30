/** Texts that grow in a captured variable while somebody else holds them or looks at them. Prints what is wrong, or that nothing is. */
const wrong = [], long = "0123456789".repeat(5);
const is = (what, seen, expected) => { if (seen !== expected) wrong.push(`${what}: ${String(seen).slice(-60)} instead of ${String(expected).slice(-60)}`); };

let live = long;
const more = a => { live += a; };
for (let i = 0; i < 400; i++) {
  const before = live, length = before.length;
  more("ab");
  is("a variable of the module", live.length, length + 2);
  is("the text before", before.length, length);
  if (live.length > 9000) live = long;
}

const known = () => {
  let g = long, seen = 0;
  const size = () => g.length, isIt = t => g === t, last = () => g[g.length - 1], add = a => { g += a; };
  for (let i = 0; i < 500; i++) {
    size();
    is("a length that is remembered", size(), long.length + i);
    add("abc"[i % 3]);
    is("the last letter", last(), "abc"[i % 3]);
    if (isIt(long + "a")) seen++;
  }
  is("the same only once", seen, 1);
};

const replaced = () => {
  let g = long;
  const add = a => { g += a; };
  for (let i = 0; i < 60; i++) {
    const before = g;
    is("the text of a callback", g.replace(/1/g, (_, at, whole) => { add("+"); return whole === before ? "y" : "n"; }), before.replaceAll("1", "y"));
    if (g.length > 2000) g = long;
  }
};

const walked = () => {
  let g = long, n = 0;
  for (const c of g) { g += c; n++; }
  is("an iterator", n + g.length, 150);
  const letters = g[Symbol.iterator]();
  letters.next();
  g += "zz";
  is("the rest of an iterator", [...letters].length, 99);
  const matches = g.matchAll(/1/g);
  g += "1";
  is("matches", [...matches].length, 10);
};

const thrown = () => {
  let g = long;
  const add = (a, f) => { g += a; f(); g += "never"; };
  for (let i = 0; i < 60; i++) {
    const length = g.length;
    try { add("s", () => { throw 1; }); } catch {}
    is("behind an exception", g.length, length + 1);
  }
};

const nested = () => {
  let g = long;
  const deep = n => { const old = g; g += n; if (n) deep(n - 1); is("a level", old.length, long.length + 9 - n); return g.length; };
  is("levels", deep(9), long.length + 10);
};

const two = () => {
  let g = long, h = g;
  const a = x => { g += x; }, b = x => { h += x; };
  for (let i = 0; i < 40; i++) { a("g"); b("h"); if (i === 20) h = g; }
  is("two variables", g + h, long + "g".repeat(40) + long + "g".repeat(21) + "h".repeat(19));
};

const names = {};
const named = () => {
  let g = long;
  const add = a => { g += a; }, at = () => names[g];
  names[long] = "first";
  names[long + "x"] = "second";
  is("a name", at(), "first");
  add("x");
  is("a name that has grown", at(), "second");
  add("y");
  is("a name that nobody has", at(), undefined);
  is("the first name", names["0123456789".repeat(5)], "first");
};

const itself = () => {
  let g = long;
  const twice = () => { g += g; }, inside = a => { g += (g += a, "z"); }, before = () => { g += (() => { g = "lost"; return "kept"; })(); };
  twice();
  is("with itself", g, long + long);
  inside("k");
  is("changed by its other half", g, long + long + "z");
  before();
  is("read before the other half", g, long + long + "zkept");
};

const waiting = async () => {
  let g = long;
  const add = async a => { const old = g; g += a; await null; g += a; return old.length; };
  for (let i = 0; i < 30; i++) {
    const length = g.length;
    is("a text over an await", await add("xy"), length);
    is("behind an await", g.length, length + 4);
  }
  g += await (async () => { g += "lost"; return "end"; })();
  is("read before an await", g, long + "xy".repeat(60) + "end");
};

for (let i = 0; i < 300; i++) for (const f of i < 5 ? [known, replaced] : i < 60 ? [walked, thrown, nested, two, named, itself] : [nested, named, itself]) f();
for (let i = 0; i < 20; i++) await waiting();
(globalThis.console?.log ?? globalThis.print)(wrong.length ? wrong.slice(0, 20).join("\n") : "nothing is wrong with texts that grow");

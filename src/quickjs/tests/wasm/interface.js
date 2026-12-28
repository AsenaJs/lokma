/**
 * What a script sees of WebAssembly, line by line. `expected.txt` holds what the stock `bun` prints for this file (`judge.ts`), and
 * `../wasm.c` compares. Left out: in which microtask a promise settles, and shared memory.
 */
{
  const W = WebAssembly;
  const show = v =>
    typeof v === "bigint"
      ? v + "n"
      : typeof v === "string"
        ? v
        : typeof v === "function"
          ? "function " + v.name
          : v === null || typeof v !== "object"
            ? String(v)
            : Array.isArray(v)
              ? "[" + v.map(show) + "]"
              : v instanceof ArrayBuffer
                ? "ArrayBuffer " + v.byteLength
                : Object.prototype.toString.call(v) + JSON.stringify(v);
  const say = (...args) => print(args.map(show).join(" "));
  const t = (name, run) => {
    try {
      say(name, run());
    } catch (e) {
      say(name, "!", e.name + ": " + e.message.replace(/ \(evaluating '.*'\)$/s, ""), e instanceof W.RuntimeError);
    }
  };
  const leb = n => {
    const o = [];
    do {
      let b = n & 127;
      n >>>= 7;
      if (n) b |= 128;
      o.push(b);
    } while (n);
    return o;
  };
  const str = s => [...leb(s.length), ...Array.from(s, c => c.charCodeAt(0))];
  const vec = a => [...leb(a.length), ...a.flat()];
  const sec = (id, b) => [id, ...leb(b.length), ...b];
  const mod = (...s) => new Uint8Array([0, 0x61, 0x73, 0x6d, 1, 0, 0, 0, ...s.flat()]);
  const I = 0x7f,
    L = 0x7e,
    F = 0x7d,
    D = 0x7c,
    FR = 0x70,
    ER = 0x6f;
  const T = (p, r) => [0x60, ...vec(p.map(x => [x])), ...vec(r.map(x => [x]))];
  const body = (...b) => {
    const c = [0, ...b.flat(), 0x0b];
    return [...leb(c.length), ...c];
  };

  const bodies = {
    unreachable: [0],
    div0: [0x41, 1, 0x41, 0, 0x6d],
    ovf: [0x41, 0x80, 0x80, 0x80, 0x80, 0x78, 0x41, 0x7f, 0x6d],
    rem0: [0x41, 1, 0x41, 0, 0x6f],
    trunc: [0x43, 0, 0, 0xc0, 0x7f, 0xa8],
    load: [0x41, 0x7f, 0x28, 2, 0],
    indnull: [0x41, 0, 0x11, 0, 0],
    indoob: [0x41, 99, 0x11, 0, 0],
    indsig: [0x41, 1, 0x11, 0, 0],
    rec: [0x10, 8],
    tget: [0x41, 99, 0x25, 0, 0xd1],
    memfill: [0x41, 0x7f, 0x41, 0, 0x41, 9, 0xfc, 11, 0, 0x41, 0],
    tabfill: [0x41, 99, 0xd0, 0x70, 0x41, 1, 0xfc, 17, 0, 0x41, 0],
    tcopy: [0x41, 99, 0x41, 0, 0x41, 1, 0xfc, 14, 0, 0, 0x41, 0],
    tset: [0x41, 99, 0xd0, 0x70, 0x26, 0, 0x41, 0],
    mcopy: [0x41, 99, 0x41, 0, 0x41, 0x7f, 0xfc, 10, 0, 0, 0x41, 0],
  };
  bodies.rec = [0x10, Object.keys(bodies).indexOf("rec")];
  const names = Object.keys(bodies);
  const m = mod(
    sec(1, vec([T([], [I]), T([I], [])])),
    sec(3, vec(names.map(() => [0]).concat([[1]]))),
    sec(4, vec([[FR, 0, 3]])),
    sec(5, vec([[0, 1]])),
    sec(
      7,
      vec(
        names
          .map((n, i) => [...str(n), 0, ...leb(i)])
          .concat([
            [...str("t"), 1, 0],
            [...str("m"), 2, 0],
          ]),
      ),
    ),
    sec(9, vec([[0, 0x41, 1, 0x0b, ...vec([[names.length]])]])),
    sec(10, vec(names.map(n => body(bodies[n])).concat([body([])]))),
  );
  const x = new W.Instance(new W.Module(m)).exports;
  for (const n of names) t(n, () => x[n]());
  t("fn", () => [
    x.div0.name,
    x.div0.length,
    String(x.div0),
    Object.prototype.toString.call(x.div0),
    Object.getOwnPropertyNames(x.div0),
    x.div0.prototype,
  ]);
  t("new", () => new x.div0());
  t("exports", () => [
    Object.isFrozen(x),
    Object.getPrototypeOf(x),
    x[Symbol.toStringTag],
    Object.prototype.toString.call(x),
    JSON.stringify(Object.getOwnPropertyDescriptor(x, "t")),
  ]);
  t("tab", () => [x.t.get(0), x.t.get(1), x.t.get(1) === x.t.get(1), x.t.length]);
  t("tabget", () => x.t.get(3));
  t("tabset", () => x.t.set(0, () => 1));
  t("tabset", () => x.t.set(5, null));
  t("tabgrow", () => [x.t.grow(2), x.t.length]);
  t("tabset0", () => [x.t.set(1), x.t.get(1)]);
  t(
    "imp0",
    () => new W.Instance(new W.Module(mod(sec(1, vec([T([], [])])), sec(2, vec([[...str("a"), ...str("b"), 0, 0]]))))),
  );
  const im = new W.Module(mod(sec(1, vec([T([], [])])), sec(2, vec([[...str("a"), ...str("b"), 0, 0]]))));
  t("imp1", () => new W.Instance(im, {}));
  t("imp2", () => new W.Instance(im, { a: {} }));
  t("imp3", () => new W.Instance(im, { a: { b: 1 } }));
  t("imp4", () => new W.Instance(im, 5));
  t("imp5", () => new W.Instance(im, { a: { b: x.div0 } }));
  t("inst", () => new W.Instance());
  const kinds = {
    mem: [2, 0, 1],
    mem2: [2, 1, 1, 2],
    tab: [1, FR, 0, 1],
    glob: [3, I, 0],
    globm: [3, I, 1],
    glob64: [3, L, 0],
  };
  for (const k in kinds) {
    const im = new W.Module(mod(sec(2, vec([[...str("a"), ...str("b"), ...kinds[k]]]))));
    for (const [n, v] of Object.entries({
      undef: undefined,
      num: 5,
      big: 5n,
      mem0: new W.Memory({ initial: 0 }),
      mem1: new W.Memory({ initial: 1 }),
      mem13: new W.Memory({ initial: 1, maximum: 3 }),
      t0: new W.Table({ element: "anyfunc", initial: 0 }),
      te: new W.Table({ element: "externref", initial: 4 }),
      g: new W.Global({ value: "i32" }, 1),
      gm: new W.Global({ value: "i32", mutable: true }, 1),
      g64: new W.Global({ value: "i64" }, 1n),
      gf: new W.Global({ value: "f32" }, 1),
    }))
      t(k + " " + n, () => !!new W.Instance(im, { a: { b: v } }));
  }
  t("g1", () => new W.Global());
  t("g2", () => new W.Global({}));
  t("g3", () => new W.Global({ value: "i64" }).value);
  t("g4", () => new W.Global({ value: "i32" }, 1n));
  t("g5", () => {
    new W.Global({ value: "i32" }, 1).value = 2;
  });
  t("g6", () => new W.Global({ value: "externref" }).value);
  t("g7", () => new W.Global({ value: "anyfunc" }).value);
  t("g8", () => new W.Global({ value: "anyfunc" }, () => 1).value);
  t("g9", () => new W.Global({ value: "externref" }, undefined).value);
  t("g10", () => new W.Global({ value: "externref" }, null).value);
  t("g11", () => new W.Global({ value: "v128" }));
  t("g12", () => new W.Global({ value: "i64" }, 1));
  t("g13", () => W.Global.prototype.valueOf.call(1));
  t("g14", () => new W.Global({ value: "i64" }, undefined).value);
  t("t1", () => new W.Table());
  t("t2", () => new W.Table({}));
  t("t3", () => new W.Table({ element: "anyfunc" }));
  t("t4", () => new W.Table({ element: "anyfunc", initial: 3, maximum: 1 }));
  t("t5", () => new W.Table({ element: "anyfunc", initial: 1e8 }));
  t("t6", () => new W.Table({ element: "externref", initial: 2 }).get(0));
  t("t7", () => new W.Table({ element: "externref", initial: 2 }, 5).get(1));
  t("t8", () => new W.Table({ element: "anyfunc", initial: 2, maximum: 2 }).grow(1));
  t("t9", () => new W.Table({ element: "anyfunc", initial: 2 }, () => 1));
  t("t10", () => new W.Table({ element: "funcref", initial: 2 }).get(0));
  t("t11", () => new W.Table({ element: "externref", initial: 2 }, undefined).get(0));
  t("t12", () => {
    const z = new W.Table({ element: "externref", initial: 1 });
    z.set(0);
    return z.get(0);
  });
  t("t13", () => {
    const z = new W.Table({ element: "externref", initial: 1 });
    z.grow(1);
    return z.get(1);
  });
  t("t14", () => new W.Table({ element: "anyfunc", initial: 1 }).get(-1));
  t("t15", () => new W.Table({ element: "anyfunc", initial: 1 }).get());
  t("t16", () => new W.Table({ element: "anyfunc", minimum: 1 }).length);
  t("me", () => [
    W.Module.exports(new W.Module(m)).slice(-2),
    W.Module.imports(im),
    W.Module.customSections(new W.Module(mod([0, 3, 1, 65, 7])), "A"),
  ]);
  t("me1", () => W.Module.exports());
  t("me2", () => W.Module.customSections(im));
  t("me3", () => W.Module.imports({}));
  t("getter", () => Object.getOwnPropertyDescriptor(W.Memory.prototype, "buffer").get.call({}));
  t("getter", () => Object.getOwnPropertyDescriptor(W.Instance.prototype, "exports").get.call({}));
  t("mg", () => W.Memory.prototype.grow.call({}));
  t("tg", () => W.Table.prototype.grow.call({}));
  t("err", () => {
    const e = new W.LinkError("q", { cause: 3 });
    return [
      e.name,
      e.message,
      e.cause,
      e instanceof Error,
      Object.getPrototypeOf(W.LinkError) === Error,
      Object.prototype.toString.call(e),
      String(W.CompileError("x")),
      new W.RuntimeError().message,
      typeof e.stack,
    ];
  });

  {
    const E = 0x6f;
    const constants = { importedStringConstants: "S" };
    const imported = (type, mutable = 0, module = "S") =>
      mod(sec(2, vec([[...str(module), ...str("hi"), 3, type, mutable]])), sec(7, vec([[...str("x"), 3, 0]])));
    const strings = { builtins: ["js-string"] };
    const wasmStrings = (member, params, results) =>
      mod(sec(1, vec([T(params, results)])), sec(2, vec([[...str("wasm:js-string"), ...str(member), 0, 0]])));
    const valueOf = (module, imports) => new W.Instance(module, imports).exports.x.value;
    t("a constant", () => valueOf(new W.Module(imported(E), constants), {}));
    t("a constant wins", () => valueOf(new W.Module(imported(E), constants), { S: { hi: "other" } }));
    t("a constant without imports", () => valueOf(new W.Module(imported(E), constants)));
    t("a constant of a module without a name", () =>
      valueOf(new W.Module(imported(E, 0, ""), { importedStringConstants: "" }), {}),
    );
    t("imports without constants", () => [
      W.Module.imports(new W.Module(imported(E), constants)),
      W.Module.imports(new W.Module(imported(E, 0, "Q"), constants)),
    ]);
    t("nobody is asked", () => {
      let asked = 0;
      valueOf(new W.Module(imported(E), constants), {
        get S() {
          asked++;
        },
      });
      return asked;
    });
    t("a mutable constant", () => new W.Module(imported(E, 1), constants));
    t("a number as a constant", () => new W.Module(imported(I), constants));
    t(
      "a function as a constant",
      () => new W.Module(mod(sec(1, vec([T([], [])])), sec(2, vec([[...str("S"), ...str("a"), 0, 0]]))), constants),
    );
    for (const [name, options] of Object.entries({
      null: null,
      number: 5,
      string: "a",
      empty: {},
      undefined: undefined,
      "constants 5": { importedStringConstants: 5 },
      "constants null": { importedStringConstants: null },
      "constants undefined": { importedStringConstants: undefined },
      "builtins 5": { builtins: 5 },
      "builtins null": { builtins: null },
      "builtins unknown": { builtins: ["nope"] },
      "builtins twice": { builtins: ["js-string", "js-string"] },
      "builtins a string": { builtins: "js-string" },
      "builtins 1": { builtins: [1] },
      "builtins none": { builtins: [] },
      "builtins a set": { builtins: new Set(["js-string"]) },
      "builtins an object": { builtins: {} },
      both: { ...constants, ...strings },
    })) {
      t("options " + name, () => W.validate(imported(E), options));
    }
    const many = Array.from({ length: 40 }, (_, i) => "set " + i);
    t("many builtins", () => W.validate(imported(E), { builtins: [...many, "js-string"] }));
    t("many builtins and a number", () => W.validate(imported(E), { builtins: [...many, 5] }));
    t("many builtins and one twice", () => W.validate(imported(E), { builtins: ["js-string", ...many, "js-string"] }));
    t("two sets with one beginning", () => W.validate(imported(E), { builtins: ["js-string\0other", "js-string"] }));
    t("builtins are looked at one by one", () => {
      const seen = [];
      const list = {
        [Symbol.iterator]: () => ({
          next() {
            seen.push("next");
            if (seen.length > 1) throw new Error("too far");
            return { value: 1, done: false };
          },
          return() {
            seen.push("return");
            return {};
          },
        }),
      };
      try {
        W.validate(imported(E), { builtins: list });
      } catch (e) {
        seen.push(e.name);
      }
      return seen;
    });
    t("options are read in order", () => {
      const asked = [];
      W.validate(imported(E), {
        get builtins() {
          asked.push("builtins");
        },
        get importedStringConstants() {
          asked.push("constants");
        },
      });
      return asked;
    });
    t("options that throw", () =>
      W.validate(imported(E), {
        get builtins() {
          throw new Error("x");
        },
      }),
    );
    t("options of a module", () => new W.Module(imported(E), 5));
    t("bytes before options", () => new W.Module(1, 5));
    t("builtins twice in a module", () => new W.Module(imported(E), { builtins: ["js-string", "js-string"] }));
    t("a function on strings", () => [
      W.validate(wasmStrings("length", [E], [I]), strings),
      W.validate(wasmStrings("charCodeAt", [E, I], [I]), strings),
      W.validate(wasmStrings("length", [E], [E]), strings),
      W.validate(wasmStrings("cast", [E], [E]), strings),
      W.validate(wasmStrings("zzz", [], []), strings),
      W.validate(wasmStrings("length", [], [])),
    ]);
    t("a function on strings with another type", () => new W.Module(wasmStrings("length", [], []), strings));
  }
  const started = mod(sec(1, vec([[0x60, 0, 0]])), sec(2, vec([[...str("a"), ...str("b"), 0, 0]])), sec(8, [0]));
  const imp = n => ({
    get a() {
      say(n, "get a");
      return {
        get b() {
          say(n, "get b");
          return () => say(n, "start");
        },
      };
    },
  });
  const run = async () => {
    say("1");
    let p = W.instantiate(started, imp("bytes"));
    say("2");
    let r = await p;
    say(Object.keys(r).join());
    say("3");
    p = W.instantiate(new W.Module(started), imp("module"));
    say("4");
    r = await p;
    say(r instanceof W.Instance);
    for (const [n, f] of Object.entries({
      c1: () => W.compile(1),
      c2: () => W.compile(new Uint8Array(3)),
      i1: () => W.instantiate(),
      i2: () => W.instantiate(started),
      i3: () => W.instantiate(started, 5),
      i4: () => W.instantiate(started, {}),
      i5: () => W.instantiate(new W.Module(started), { a: { b: 1 } }),
      i6: () => W.instantiate(started, null),
      i7: () => W.instantiate(new W.Module(started), null),
    }))
      await f().then(
        x => say(n, x),
        e => say(n, e.name, e.message.replace(/ \(evalu.*/, "")),
      );
    const d = [];
    new W.Memory({
      get shared() {
        d.push("shared");
      },
      get maximum() {
        d.push("max");
      },
      get minimum() {
        d.push("min");
      },
      get initial() {
        d.push("init");
        return 1;
      },
      get address() {
        d.push("address");
      },
      get index() {
        d.push("index");
      },
    });
    say(d.join());
    const e = [];
    new W.Table({
      get element() {
        e.push("element");
        return "anyfunc";
      },
      get maximum() {
        e.push("max");
      },
      get minimum() {
        e.push("min");
      },
      get initial() {
        e.push("init");
        return 1;
      },
      get address() {
        e.push("address");
      },
    });
    say(e.join());
    const g = [];
    new W.Global(
      {
        get value() {
          g.push("value");
          return "i32";
        },
        get mutable() {
          g.push("mutable");
        },
      },
      {
        valueOf() {
          g.push("v");
          return 1;
        },
      },
    );
    say(g.join());
    t("1", () => new W.Memory({ initial: 1, minimum: 1 }));
    t("2", () => new W.Memory({ minimum: 1 }).buffer.byteLength);
    t("3", () => new W.Memory({ initial: 1, maximum: 65537 }));
    t("4", () => new W.Memory({ initial: 1, maximum: 65536 }).grow(70000));
    t("6", () => new W.Memory({ initial: 1 }).grow());
    t("7", () => new W.Memory({ initial: 1 }).grow(-1));
    t("7", () => new W.Memory({ initial: 1 }).grow("1"));
    const tf = new W.Table({ element: "anyfunc", initial: 1 }),
      te = new W.Table({ element: "externref", initial: 1 });
    t("8", () => tf.set(0, undefined));
    t("9", () => tf.grow(1, undefined));
    t("10", () => new W.Global({ value: "anyfunc" }, undefined).value);
    t("11", () => te.set(0, undefined));
    t("12", () => te.get(0));
    t("13", () => tf.set());
    t("14", () => new W.Table({ element: "anyfunc", initial: 1 }, undefined).get(0));
    t("15", () => tf.grow(1, 5));
    t("16", () => te.grow(1, 5));
    t("17", () => te.get(1));
    t("18", () => tf.grow(0));
    t("19", () => W.Module.customSections(new W.Module(mod()), undefined));
    t("20", () => W.Module.customSections(new W.Module(mod()), "").length);
    t("21", () => new W.Global({ value: "i64", mutable: true }, "5").value);
    t("22", () => {
      const g = new W.Global({ value: "f32", mutable: true }, 1.1);
      g.value = 0.1;
      return g.value;
    });
    t("23", () => new W.Module(new DataView(mod().buffer)) + "");
    t("24", () => new W.Module(mod().buffer) + "");
    t("25", () => W.validate(new Uint8Array(mod().buffer, 0, 4)));
    t("27", () => new (class X extends W.Memory {})({ initial: 1 }) instanceof W.Memory);
    t("28", () => {
      const a = new W.Memory({ initial: 1 });
      a.x = 1;
      return Object.keys(a);
    });
    t("29", () => {
      const e = W.RuntimeError("a");
      return e instanceof W.RuntimeError;
    });
    t("30", () => Object.getOwnPropertyNames(W.RuntimeError.prototype).join());
  };
  /** Forms of modules that no compiler here writes, and broken ones: whether each is valid. */
  const plain = [sec(1, vec([T([], [I]), T([I], [I])])), sec(3, vec([[0], [1]]))];
  const code = sec(10, vec([body([0x41, 7]), body([0x20, 0])]));
  const named = bytes => mod(...plain, sec(7, vec([[...leb(bytes.length), ...bytes, 0, 0]])), code);
  const one = (...b) =>
    mod(
      sec(1, vec([T([], [I]), T([I], [I])])),
      sec(3, vec([[0], [1]])),
      sec(
        4,
        vec([
          [FR, 0, 4],
          [ER, 0, 2],
        ]),
      ),
      sec(5, vec([[0, 1]])),
      sec(10, vec([body(b), body([0x20, 0])])),
    );
  const elements = list =>
    mod(
      ...plain,
      sec(
        4,
        vec([
          [FR, 0, 4],
          [FR, 0, 4],
          [ER, 0, 2],
        ]),
      ),
      sec(
        7,
        vec([
          [...str("t"), 1, 0],
          [...str("u"), 1, 1],
        ]),
      ),
      sec(9, vec(list)),
      code,
    );
  const global = (type, mutable, ...init) =>
    mod(
      ...plain,
      sec(
        6,
        vec([
          [I, 0, 0x41, 5, 0x0b],
          [type, mutable, ...init, 0x0b],
        ]),
      ),
      sec(7, vec([[...str("g"), 3, 1]])),
      code,
    );
  const forms = {
    "name of two bytes": named([0xc3, 0xa9]),
    "name of three bytes": named([0xe2, 0x82, 0xac]),
    "name of four bytes": named([0xf0, 0x9f, 0x98, 0x80]),
    "name cut off": named([0xe2, 0x82]),
    "name too long for its letter": named([0xc0, 0xaf]),
    "name with a longer form": named([0xe0, 0x80, 0xaf]),
    "name with half a pair": named([0xed, 0xa0, 0x80]),
    "name beyond Unicode": named([0xf4, 0x90, 0x80, 0x80]),
    "name with a lost end": named([0x80]),
    "name with a wrong end": named([0xc3, 0x41]),
    "two exports of one name": mod(
      ...plain,
      sec(
        7,
        vec([
          [...str("a"), 0, 0],
          [...str("a"), 0, 1],
        ]),
      ),
      code,
    ),
    "export of nothing": mod(...plain, sec(7, vec([[...str("a"), 0, 2]])), code),
    "global by arithmetic": global(I, 0, 0x23, 0, 0x41, 3, 0x6c, 0x41, 1, 0x6b, 0x41, 2, 0x6a),
    "long global by arithmetic": global(L, 1, 0x42, 3, 0x42, 4, 0x7e, 0x42, 1, 0x7d, 0x42, 2, 0x7c),
    "global of another type": global(L, 0, 0x41, 3),
    "global without a value": global(I, 0),
    "global with two values": global(I, 0, 0x41, 1, 0x41, 2),
    "global by an addition of one": global(I, 0, 0x41, 1, 0x6a),
    "global by a division": global(I, 0, 0x41, 1, 0x41, 1, 0x6d),
    "global with a function": global(FR, 1, 0xd2, 1),
    "global with a function that is not there": global(FR, 1, 0xd2, 9),
    "global with a flag of 2": global(I, 2, 0x41, 1),
    "elements by functions": elements([[0, 0x41, 1, 0x0b, 2, 0, 1]]),
    "elements for a named table": elements([[2, 1, 0x41, 1, 0x0b, 0, 2, 0, 1]]),
    "elements by expressions": elements([[4, 0x41, 0, 0x0b, 3, 0xd2, 1, 0x0b, 0xd0, FR, 0x0b, 0xd2, 0, 0x0b]]),
    "elements by expressions for a named table": elements([[6, 1, 0x41, 0, 0x0b, FR, 1, 0xd2, 1, 0x0b]]),
    "passive and declared elements": elements([
      [1, 0, 1, 0],
      [3, 0, 1, 0],
      [5, FR, 1, 0xd0, FR, 0x0b],
      [7, ER, 1, 0xd0, ER, 0x0b],
    ]),
    "elements of another type": elements([[6, 2, 0x41, 0, 0x0b, FR, 1, 0xd2, 1, 0x0b]]),
    "an element of another type": elements([[5, FR, 1, 0xd0, ER, 0x0b]]),
    "elements of a kind that is not there": elements([[1, 1, 1, 0]]),
    "elements with a flag of 8": elements([[8, 0, 1, 0]]),
    "elements for no table": elements([[2, 7, 0x41, 1, 0x0b, 0, 1, 0]]),
    "elements beyond the table": elements([[0, 0x41, 3, 0x0b, 2, 0, 1]]),
    "data for memory 0": mod(
      ...plain,
      sec(5, vec([[0, 1]])),
      sec(7, vec([[...str("m"), 2, 0]])),
      code,
      sec(11, vec([[2, 0, 0x41, 3, 0x0b, 2, 8, 9]])),
    ),
    "data beyond the memory": mod(
      ...plain,
      sec(5, vec([[0, 1]])),
      code,
      sec(11, vec([[0, 0x41, 0xff, 0xff, 3, 0x0b, 2, 8, 9]])),
    ),
    "data without a memory": mod(...plain, code, sec(11, vec([[0, 0x41, 3, 0x0b, 2, 8, 9]]))),
    "another number of data": mod(...plain, sec(5, vec([[0, 1]])), sec(12, [2]), code, sec(11, vec([[1, 1, 8]]))),
    "sections in another order": mod(plain[1], plain[0], code),
    "a section twice": mod(plain[0], ...plain, code),
    "no bodies": mod(...plain),
    "one body": mod(...plain, sec(10, vec([body([0x41, 7])]))),
    "bytes behind a section": mod(...plain, [10, ...leb(code.length - 1), ...code.slice(2), 0]),
    "start with a result": mod(...plain, sec(8, [0]), code),
    "a number of six bytes": mod([1, 0x80, 0x80, 0x80, 0x80, 0x80, 0]),
    "a number of 33 bits": mod([1, 0xff, 0xff, 0xff, 0xff, 0x1f]),
    "a zero of five bytes": mod([1, 0x81, 0x80, 0x80, 0x80, 0, 0]),
    "a constant of 33 bits": one(0x41, 0xff, 0xff, 0xff, 0xff, 0x0f),
    "a constant of five bytes": one(0x41, 0xff, 0xff, 0xff, 0xff, 0x07),
    "a negative constant of five bytes": one(0x41, 0x80, 0x80, 0x80, 0x80, 0x78),
    "a jump over a value": one(0x02, I, 0x41, 1, 0x41, 2, 0x0d, 0, 0x1a, 0x41, 3, 0x0b),
    "a jump without its value": one(0x02, I, 0x41, 2, 0x0d, 0, 0x41, 3, 0x0b),
    "a jump behind a jump": one(0x02, I, 0x41, 1, 0x0c, 0, 0x0d, 0, 0x0b),
    "a table of jumps behind a jump": one(0x02, I, 0x41, 1, 0x0c, 0, 0x0e, 1, 0, 1, 0x0b),
    "a jump to nowhere": one(0x41, 1, 0x0c, 5),
    "an else for nobody": one(0x41, 1, 0x05),
    "an if with a result and no else": one(0x41, 1, 0x04, I, 0x41, 1, 0x0b),
    "an if that takes and gives": one(0x41, 1, 0x41, 1, 0x04, 1, 0x41, 1, 0x6a, 0x0b),
    "a value too many": one(0x41, 1, 0x41, 2),
    "a value too few": one(),
    "a variable that is not there": one(0x20, 0),
    "a select of references": one(0xd0, FR, 0xd0, FR, 0x41, 1, 0x1b, 0xd1),
    "a select of references with a type": one(0xd0, FR, 0xd0, FR, 0x41, 1, 0x1c, 1, FR, 0xd1),
    "a select with two types": one(0x41, 1, 0x41, 1, 0x41, 1, 0x1c, 2, I, I),
    "a select of two types": one(0x41, 1, 0x42, 1, 0x41, 1, 0x1b, 0x1a, 0x41, 1),
    "a select after the end": one(0x00, 0x1b),
    "a block behind a jump": one(0x00, 0x02, I, 0x41, 1, 0x0b),
    "a question about a number": one(0x41, 1, 0xd1),
    "a reference to a function that is not declared": one(0xd2, 0, 0xd1),
    "an alignment above the access": one(0x41, 0, 0x28, 3, 0),
    "elements that are not there": one(0xfc, 13, 0, 0x41, 1),
    "data without their number": one(0xfc, 9, 0, 0x41, 1),
    "a call through a table of values": one(0x41, 0, 0x11, 0, 1),
    "a copy between tables of two types": one(0x41, 0, 0x41, 0, 0x41, 0, 0xfc, 14, 0, 1, 0x41, 1),
    "an instruction that is not there": one(0xff),
    "a long instruction that is not there": one(0xfc, 99),
    "a table of 10000001": mod(sec(4, vec([[FR, 0, ...leb(10000001)]]))),
    "a memory of 65537 pages": mod(sec(5, vec([[0, ...leb(65537)]]))),
    "a memory with a maximum below its size": mod(sec(5, vec([[1, 2, 1]]))),
    "an unnamed section": mod([0, 0]),
    "an import of kind 9": mod(sec(2, vec([[...str("a"), ...str("b"), 9, 0]]))),
    "a section 99": mod([99, 0]),
  };
  for (const name in forms) {
    const valid = W.validate(forms[name]);
    say(name, valid);
    if (!valid) {
      t("  ", () => {
        try {
          new W.Module(forms[name]);
        } catch (e) {
          return e.name;
        }
      });
      continue;
    }
    t("  ", () => {
      const e = new W.Instance(new W.Module(forms[name])).exports;
      return Object.entries(e).map(
        ([n, v]) =>
          n +
          "=" +
          (v instanceof W.Global
            ? show(v.value)
            : v instanceof W.Table
              ? show(Array.from({ length: v.length }, (_, i) => v.get(i)))
              : v instanceof W.Memory
                ? new Uint8Array(v.buffer).slice(0, 8)
                : show(v)),
      );
    });
  }
  {
    const bytes = mod(...plain, sec(7, vec([[...str("f"), 0, 0]])), code);
    const shared = new SharedArrayBuffer(bytes.length);
    new Uint8Array(shared).set(bytes);
    say("shared bytes", new W.Instance(new W.Module(shared)).exports.f(), W.validate(new Uint8Array(shared, 0, 4)));
    t("address i32", () => new W.Memory({ initial: 1, address: "i32" }).buffer.byteLength);
    t("table address i32", () => new W.Table({ initial: 1, element: "externref", address: "i32" }).length);
    const table = new W.Module(mod(sec(2, vec([[...str("a"), ...str("b"), 1, FR, 1, 1, 2]]))));
    t(
      "table without a maximum",
      () => new W.Instance(table, { a: { b: new W.Table({ element: "anyfunc", initial: 1 }) } }),
    );
    t(
      "table with a larger maximum",
      () => new W.Instance(table, { a: { b: new W.Table({ element: "anyfunc", initial: 1, maximum: 9 }) } }),
    );
    t(
      "table that fits",
      () => !!new W.Instance(table, { a: { b: new W.Table({ element: "anyfunc", initial: 1, maximum: 2 }) } }),
    );
    const given = new W.Module(
      mod(
        sec(1, vec([T([], [ER])])),
        sec(
          2,
          vec([
            [...str("a"), ...str("b"), 3, ER, 0],
            [...str("a"), ...str("c"), 3, FR, 0],
          ]),
        ),
        sec(3, vec([[0]])),
        sec(4, vec([[ER, 0, 2]])),
        sec(6, vec([[ER, 1, 0x23, 0, 0x0b]])),
        sec(
          7,
          vec([
            [...str("f"), 0, 0],
            [...str("t"), 1, 0],
            [...str("g"), 3, 2],
            [...str("c"), 3, 1],
          ]),
        ),
        sec(9, vec([[6, 0, 0x41, 1, 0x0b, ER, 1, 0x23, 0, 0x0b]])),
        sec(10, vec([body([0x23, 2])])),
      ),
    );
    t("references given", () => {
      const e = new W.Instance(given, { a: { b: "text", c: null } }).exports;
      e.g.value = 5n;
      return [e.f(), e.t.get(1), e.t.get(0), e.g.value, e.c.value];
    });
    t("a function that is none", () => new W.Instance(given, { a: { b: 1, c: () => 1 } }));
    t("three results", () =>
      new W.Instance(
        new W.Module(
          mod(
            sec(1, vec([T([], [I, L, D])])),
            sec(3, vec([[0]])),
            sec(7, vec([[...str("f"), 0, 0]])),
            sec(10, vec([body([0x41, 1, 0x42, 2, 0x44, 0, 0, 0, 0, 0, 0, 0xf8, 0x3f])])),
          ),
        ),
      ).exports.f(),
    );
    const several = results =>
      new W.Instance(
        new W.Module(
          mod(
            sec(1, vec([T([], [I, L])])),
            sec(2, vec([[...str("a"), ...str("b"), 0, 0]])),
            sec(3, vec([[0]])),
            sec(7, vec([[...str("f"), 0, 1]])),
            sec(10, vec([body([0x10, 0])])),
          ),
        ),
        { a: { b: () => results } },
      ).exports.f();
    t("two results from a script", () => several([1.5, 2n]));
    t("two results from a set", () => several(new Set([3, 4n])));
    t("two results from a number", () => {
      Number.prototype[Symbol.iterator] = function* () {
        yield* [6, 7n];
      };
      try {
        return several(5);
      } finally {
        delete Number.prototype[Symbol.iterator];
      }
    });
    t("an iterator that is asked for once", () => {
      let asked = 0;
      const iterator = function* () {
        yield* [6, 7n];
      };
      Object.defineProperty(Number.prototype, Symbol.iterator, {
        configurable: true,
        get: () => (asked++ ? 1 : iterator),
      });
      try {
        return [several(5), asked];
      } finally {
        delete Number.prototype[Symbol.iterator];
      }
    });
    t("three results in place of two", () => several([1, 2n, 3]));
    t("an object without an iterator", () => several({}));
    t("a type with something behind it", () => new W.Global({ value: "i32\0junk" }));
    t("an element with something behind it", () => new W.Table({ element: "externref\0junk", initial: 1 }));
    t("an address with something behind it", () => !!new W.Memory({ address: "i32\0junk", initial: 1 }));
    t("one result in place of two", () => several([1]));
    t("no list in place of two", () => several(1));
    t("two results of other types", () => several([1, 2]));
  }
  run()
    .catch(e => print("failed", e, e.stack))
    .then(() => globalThis.finished?.());
}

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
  run()
    .catch(e => print("failed", e, e.stack))
    .then(() => globalThis.finished?.());
}

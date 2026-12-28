/**
 * Small modules that cost much: what compiling and instantiating them takes in time and memory. `shell.c` runs this file (`memory` is its own), and
 * so does `bun`. `SCALE` is set in front of it: with twice the scale everything should take twice as long and as much. How far the interrupt handler is
 * asked on the way is in `../wasm.c`, which has some of these modules too.
 */
globalThis.print ??= (...args) => console.log(args.join(" "));
globalThis.now ??= () => performance.now();
{
  const W = WebAssembly;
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
  const cat = (...parts) => {
    let n = 0;
    for (const p of parts) n += p.length;
    const u = new Uint8Array(n);
    n = 0;
    for (const p of parts) {
      u.set(p, n);
      n += p.length;
    }
    return u;
  };
  const rep = (b, n) => {
    const u = new Uint8Array(b.length * n);
    for (let i = 0; i < b.length; i++) for (let k = 0; k < n; k++) u[k * b.length + i] = b[i];
    return u;
  };
  const sec = (id, ...p) => {
    const b = cat(...p);
    return cat([id], leb(b.length), b);
  };
  const head = [0, 0x61, 0x73, 0x6d, 1, 0, 0, 0];
  const fn = (...p) => {
    const b = cat(...p);
    return cat(leb(b.length), b);
  };
  const I = 0x7f;
  const wide = (p, r) => cat([0x60], leb(p), rep([I], p), leb(r), rep([I], r));
  const one = (types, type, ...body) =>
    cat(head, sec(1, ...types), sec(3, [1, type]), sec(10, [1], fn([0], ...body, [0x0b])));
  const Z = k => (k * SCALE) | 0;
  const cases = {
    "many exported globals": () => {
      const n = Z(60000);
      const names = [];
      for (let i = 0; i < n; i++) {
        const s = "g" + i;
        names.push(
          cat(
            [s.length],
            Uint8Array.from(s, c => c.charCodeAt(0)),
            [3],
            leb(i),
          ),
        );
      }
      return cat(head, sec(6, leb(n), rep([I, 0, 0x41, 0, 0x0b], n)), sec(7, leb(n), ...names));
    },
    "many exported functions": () => {
      const n = Z(60000);
      const names = [];
      for (let i = 0; i < n; i++) {
        const s = "f" + i;
        names.push(
          cat(
            [s.length],
            Uint8Array.from(s, c => c.charCodeAt(0)),
            [0, 0],
          ),
        );
      }
      return cat(head, sec(1, [1, 0x60, 0, 0]), sec(3, [1, 0]), sec(7, leb(n), ...names), sec(10, [1, 2, 0, 0x0b]));
    },
    "jumps with many values": () =>
      one(
        [[1], wide(0, 1000)],
        0,
        [0x02, 0],
        [0x41, 1],
        rep([0x41, 1], 1000),
        rep([0x41, 0, 0x0d, 0], Z(5000)),
        [0x0c, 0, 0x0b],
      ),
    "a table of jumps with many values": () => {
      const L = Z(3000);
      return one(
        [[1], wide(0, 1000)],
        0,
        rep([0x02, 0], L),
        [0x41, 1],
        rep([0x41, 1], 1000),
        [0x41, 0, 0x0e],
        leb(L - 1),
        ...Array.from({ length: L }, (_, i) => leb(i)),
        rep([0x0b], L),
      );
    },
    "returns with many values": () =>
      one([[1], wide(0, 1000)], 0, rep([0x41, 1], 1001), rep([0x41, 0, 0x0d, 0], Z(5000)), [0x0f]),
    "functions with many variables": () => {
      const n = Z(20000);
      return cat(
        head,
        sec(1, [1, 0x60, 0, 0]),
        sec(3, leb(n), rep([0], n)),
        sec(10, leb(n), rep([6, 1, 0xd0, 0x86, 3, I, 0x0b], n)),
      );
    },
    "functions with many parameters": () => {
      const n = Z(200000);
      return cat(head, sec(1, [1], wide(1000, 0)), sec(3, leb(n), rep([0], n)), sec(10, leb(n), rep([2, 0, 0x0b], n)));
    },
    "calls that nothing reaches": () =>
      cat(
        head,
        sec(1, [2], wide(1000, 1000), [0x60, 0, 0]),
        sec(3, [2, 0, 1]),
        sec(10, [2], fn([0, 0, 0x0b]), fn([0, 0x00], rep([0x10, 0, 0x0c, 0], Z(300000)), [0x0b])),
      ),
    "blocks with many values": () => one([[1], wide(0, 1000)], 0, [0x00], rep([0x02, 0, 0x00, 0x0b, 0x00], Z(300000))),
    "large tables": () => cat(head, sec(4, leb(Z(60)), rep([0x6f, 0, 0x80, 0xad, 0xe2, 4], Z(60)))),
    "types that collide": () => {
      const n = Z(30000);
      const all = [];
      for (let i = 0; i < n; i++) {
        const a = [];
        for (let k = 0; k < 16; k++) a.push([I, 0x7e][(i >> k) & 1]);
        all.push(cat([0x60, 16], a, [0]));
      }
      return cat(head, sec(1, leb(n), ...all));
    },
  };
  for (const name in cases) {
    const b = cases[name]();
    const m0 = globalThis.memory ? memory() : 0;
    let t = now(),
      m,
      r;
    try {
      m = new W.Module(b);
      r = "ok";
    } catch (e) {
      r = e.name + " " + e.message.slice(0, 60);
    }
    const c = now() - t;
    const m1 = globalThis.memory ? memory() : 0;
    t = now();
    let i,
      q = "";
    if (m && !name.startsWith("large tables"))
      try {
        i = new W.Instance(m);
        q = "ok";
      } catch (e) {
        q = e.name + " " + e.message.slice(0, 50);
      }
    print(
      name + ": bytes",
      b.length,
      r,
      "compile ms",
      c.toFixed(1),
      "module",
      m1 - m0,
      "x" + ((m1 - m0) / b.length).toFixed(1),
      "instance ms",
      (now() - t).toFixed(1),
      q,
    );
  }
}

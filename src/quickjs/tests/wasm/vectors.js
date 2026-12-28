/**
 * Every instruction on vectors with values that are hard: the ends of each kind of number, zeros of both signs, infinities, NaN, halves. One line for
 * each instruction with a number for all its results. `expected-vectors.txt` holds what the stock `bun` prints (`judge.ts`), node.js prints the same.
 * A NaN that arithmetic has made may have any bits, so it is replaced by one before it counts.
 *
 * Then the instructions with a lane, reads and writes up to the last byte and one too far, numbers that name no instruction, and vectors in variables,
 * globals, blocks and calls.
 */
{
  const leb = n => {
    const o = [];
    do {
      const b = n % 128;
      n = Math.floor(n / 128);
      o.push(n ? b | 128 : b);
    } while (n);
    return o;
  };
  const vec = a => [...leb(a.length), ...a.flat()];
  const sec = (id, b) => [id, ...leb(b.length), ...b];
  const I32 = 0x7f;
  const I64 = 0x7e;
  const F32 = 0x7d;
  const F64 = 0x7c;
  const V = 0x7b;
  /** One function without operands, with a variable of each type, and 3 pages of memory in which the inputs begin at 0, 16 and 32. */
  const module = (...code) => {
    const body = [...vec([V, V, V, I32, I64, F32, F64].map(t => [1, t])), ...code.flat(), 0x0b];
    return new Uint8Array([
      0,
      0x61,
      0x73,
      0x6d,
      1,
      0,
      0,
      0,
      ...sec(1, [1, 0x60, 0, 0]),
      ...sec(3, [1, 0]),
      ...sec(5, [1, 0, 3]),
      ...sec(
        7,
        vec([
          [1, 109, 2, 0],
          [1, 102, 0, 0],
        ]),
      ),
      ...sec(10, vec([[...leb(body.length), ...body]])),
    ]);
  };
  const v = n => [0xfd, ...leb(n)];
  const input = at => [0x41, 0, ...v(0), 0, at];
  const count = [0x41, 0, 0x28, 2, 16];
  const stored = code => [0x41, 0, ...code, ...v(11), 0, 64];
  const run = (...code) => new WebAssembly.Instance(new WebAssembly.Module(module(...code))).exports;

  const range = (a, b) => Array.from({ length: b - a + 1 }, (_, i) => a + i);
  const ONE = [
    77,
    94,
    95,
    96,
    97,
    98,
    ...range(103, 106),
    116,
    117,
    122,
    ...range(124, 129),
    ...range(135, 138),
    148,
    160,
    161,
    ...range(167, 170),
    192,
    193,
    ...range(199, 202),
    224,
    225,
    227,
    236,
    237,
    239,
    ...range(248, 255),
  ];
  const TWO = [
    14,
    ...range(35, 76),
    ...range(78, 81),
    101,
    102,
    ...range(110, 115),
    ...range(118, 121),
    123,
    130,
    133,
    134,
    ...range(142, 147),
    ...range(149, 153),
    ...range(155, 159),
    174,
    177,
    ...range(181, 186),
    ...range(188, 191),
    206,
    209,
    ...range(213, 223),
    ...range(228, 235),
    ...range(240, 247),
  ];
  const SHIFT = [...range(107, 109), ...range(139, 141), ...range(171, 173), ...range(203, 205)];
  const TEST = [83, 99, 100, 131, 132, 163, 164, 195, 196];
  const MAKES_NAN32 = new Set([94, ...range(103, 106), ...range(227, 233)]);
  const MAKES_NAN64 = new Set([95, 116, 117, 122, 148, ...range(239, 245)]);

  const inputs = [];
  const add = (type, ...values) => {
    const lanes = 16 / type.BYTES_PER_ELEMENT;
    for (let i = 0; i < values.length; i += 1)
      inputs.push(
        new Uint8Array(
          type.from({ length: lanes }, (_, n) => values[(i + n * (i % 3 ? 1 : 3)) % values.length]).buffer,
        ),
      );
  };
  add(Uint8Array, 0, 1, 2, 127, 128, 129, 254, 255, 16, 15, 17, 85, 170);
  add(Uint16Array, 0, 1, 127, 128, 255, 256, 32767, 32768, 32769, 65408, 65535, 21845);
  add(Uint32Array, 0, 1, 32767, 32768, 65535, 65536, 0x7fffffff, 0x80000000, 0x80000001, 0xffff8000, 0xffffffff);
  add(
    BigUint64Array,
    0n,
    1n,
    0xffffffffn,
    0x100000000n,
    0x7fffffffffffffffn,
    0x8000000000000000n,
    0xffffffffffffffffn,
    0xffffffff80000000n,
  );
  add(
    Float32Array,
    0,
    -0,
    1,
    -1,
    0.5,
    1.5,
    2.5,
    -2.5,
    NaN,
    Infinity,
    -Infinity,
    3.4e38,
    1e-40,
    2147483520,
    2147483648,
    -2147483648,
    -2147483904,
    4294967040,
    4294967296,
    -0.9,
    8388609,
    0.1,
  );
  add(
    Float64Array,
    0,
    -0,
    1,
    -1,
    0.5,
    1.5,
    2.5,
    -2.5,
    NaN,
    Infinity,
    -Infinity,
    1.7e308,
    5e-324,
    2147483647,
    2147483647.5,
    2147483648,
    -2147483648.9,
    -2147483649,
    4294967295,
    4294967295.9,
    4294967296,
    -0.9,
    3.4028235677973366e38,
    1e-46,
    0.1,
  );
  inputs.push(
    new Uint8Array(new Uint32Array([0x7fa00001, 0xffc12345, 0x7f800001, 0xffffffff]).buffer),
    new Uint8Array(new BigUint64Array([0x7ff4000000000001n, 0xfff8000012345678n]).buffer),
  );

  let hash = 0;
  const count1 = bytes => {
    for (const byte of bytes) hash = Math.imul(hash ^ byte, 16777619) + 1;
  };
  const line = name => {
    print(name, hash >>> 0);
    hash = 2166136261;
  };
  const plain = (n, bytes) => {
    if (MAKES_NAN32.has(n)) {
      const f = new Float32Array(bytes.buffer, bytes.byteOffset, 4);
      const u = new Uint32Array(bytes.buffer, bytes.byteOffset, 4);
      f.forEach((x, i) => x !== x && (u[i] = 0x7fc00000));
    } else if (MAKES_NAN64.has(n)) {
      const f = new Float64Array(bytes.buffer, bytes.byteOffset, 2);
      const u = new BigUint64Array(bytes.buffer, bytes.byteOffset, 2);
      f.forEach((x, i) => x !== x && (u[i] = 0x7ff8000000000000n));
    }
    return bytes;
  };
  line("begin");
  for (const n of ONE.concat(TWO, SHIFT, TEST).sort((a, b) => a - b)) {
    const isTwo = TWO.includes(n);
    const isShift = SHIFT.includes(n);
    const code = [...input(0), ...(isTwo ? input(16) : isShift ? count : []), ...v(n)];
    const e = run(TEST.includes(n) ? [0x41, 0, ...code, 0x36, 2, 64] : stored(code));
    const memory = new Uint8Array(e.m.buffer);
    for (const a of inputs) {
      memory.set(a);
      for (const b of isTwo
        ? inputs
        : isShift
          ? range(0, 70)
              .concat(255, 256)
              .map(x => new Uint8Array(new Uint32Array([x]).buffer))
          : [a]) {
        memory.set(b, 16);
        e.f();
        count1(plain(n, memory.subarray(64, 80)));
      }
    }
    line(n);
  }
  const three = (name, code, others = inputs) => {
    const e = run(code);
    const memory = new Uint8Array(e.m.buffer);
    memory.set(range(201, 216), memory.length - 16);
    for (const a of inputs) {
      for (const b of others) {
        memory.set(a);
        memory.set(b, 16);
        memory.set(inputs[(a[3] + b[5] + b[2]) % inputs.length], 32);
        e.f();
        count1(memory.subarray(64, 96));
        count1(memory.subarray(memory.length - 16));
      }
    }
    line(name);
  };
  three("bitselect", stored([...input(0), ...input(16), ...input(32), ...v(82)]));
  three("select", stored([...input(0), ...input(16), ...count, 0x1b]));
  three("select with a type", stored([...input(0), ...input(16), ...count, 0x1c, 1, V]));
  [
    range(0, 15),
    range(16, 31),
    range(0, 31).filter(i => i % 2),
    [3, 2, 1, 0, 31, 30, 29, 28, 0, 0, 0, 0, 16, 17, 18, 19],
    Array(16).fill(7),
  ].forEach((lanes, i) => three("shuffle " + i, stored([...input(0), ...input(16), ...v(13), ...lanes])));
  const few = inputs.slice(0, 9);
  for (const [name, load, splat, takes, puts, lanes, store] of [
    ["8", [0x2d, 0], 15, [21, 22], 23, 16, [0x36, 2]],
    ["16", [0x2f, 1], 16, [24, 25], 26, 8, [0x36, 2]],
    ["32", [0x28, 2], 17, [27], 28, 4, [0x36, 2]],
    ["64", [0x29, 3], 18, [29], 30, 2, [0x37, 3]],
    ["f32", [0x2a, 2], 19, [31], 32, 4, [0x38, 2]],
    ["f64", [0x2b, 3], 20, [33], 34, 2, [0x39, 3]],
  ]) {
    const number = [0x41, 0, ...load, 16];
    three("splat " + name, stored([...number, ...v(splat)]), few);
    for (let lane = 0; lane < lanes; lane++) {
      for (const take of takes)
        three(`take ${take} ${lane}`, [0x41, 0, ...input(0), ...v(take), lane, ...store, 64], [few[0]]);
      three(`put ${puts} ${lane}`, stored([...input(0), ...number, ...v(puts), lane]), few);
    }
  }
  const traps = code => {
    try {
      run(code).f();
      return "no trap";
    } catch (e) {
      return e.name;
    }
  };
  const END = 3 * 65536;
  [
    [0, 16],
    [1, 8],
    [2, 8],
    [3, 8],
    [4, 8],
    [5, 8],
    [6, 8],
    [7, 1],
    [8, 2],
    [9, 4],
    [10, 8],
    [92, 4],
    [93, 8],
  ].forEach(([n, size]) => {
    three("read " + n, stored([0x41, 0, ...v(n), 0, 5]), few);
    three("read " + n + " from afar", stored([0x41, ...leb(0), ...v(n), 0, ...leb(END - size)]), [few[0]]);
    print(
      traps([0x41, 1, ...v(n), 0, ...leb(END - size), 0x1a]),
      traps([0x41, 0x7f, ...v(n), 0, 0, 0x1a]),
      traps([0x41, 0, ...v(n), 0, ...leb(4294967295), 0x1a]),
    );
  });
  [84, 85, 86, 87].forEach((n, i) => {
    const size = 1 << i;
    three(`read ${n} from afar`, stored([0x41, 0, ...input(16), ...v(n), 0, ...leb(END - size), 0]), [few[1]]);
    three(`write ${n + 4} from afar`, [0x41, 0, ...input(0), ...v(n + 4), 0, ...leb(END - size), 0], [few[1]]);
    for (let lane = 0; lane < 16 / size; lane++) {
      three(`read ${n} ${lane}`, stored([0x41, 3, ...input(16), ...v(n), 0, 2, lane]), few);
      three(`write ${n + 4} ${lane}`, [0x41, 1, ...input(0), ...v(n + 4), 0, 69, lane], [few[1]]);
    }
    print(
      traps([0x41, 1, ...input(0), ...v(n), 0, ...leb(END - size), 0, 0x1a]),
      traps([0x41, 1, ...input(0), ...v(n + 4), 0, ...leb(END - size), 0]),
      traps([0x41, 0, ...input(0), ...v(n + 4), 0, ...leb(END - size), 0]),
    );
    print(
      traps([0x41, 0, ...input(0), ...v(n), 0, 0, 16 / size, 0x1a]),
      traps([0x41, 0, ...input(0), ...v(n), i + 1, 0, 0, 0x1a]),
    );
  });
  three("write 11 from afar", [0x41, 0, ...input(0), ...v(11), 0, ...leb(END - 16)], [few[1]]);
  print(
    traps([0x41, 1, ...input(0), ...v(11), 0, ...leb(END - 16)]),
    traps([0x41, 0, ...input(0), ...v(11), 0, ...leb(END - 16)]),
    traps([0x41, 0, ...input(0), ...v(11), 5, 0]),
  );
  print(
    [154, 162, 165, 166, 175, 176, 178, 179, 180, 187, 194, 197, 198, 207, 208, 210, 211, 212, 226, 238].map(n =>
      [ONE, TWO, SHIFT].some((_, i) =>
        WebAssembly.validate(module(input(0), i === 1 ? input(16) : i === 2 ? count : [], v(n), 0x1a)),
      ),
    ),
  );

  const T = (p, r) => [0x60, ...vec(p.map(x => [x])), ...vec(r.map(x => [x]))];
  const constant = n => [...v(12), ...range(n, n + 15)];
  const body = (locals, ...code) => {
    const c = [...vec(locals), ...code.flat(), 0x0b];
    return [...leb(c.length), ...c];
  };
  const name = s => [s.length, ...Array.from(s, c => c.charCodeAt(0))];
  const bytes = new Uint8Array([
    0,
    0x61,
    0x73,
    0x6d,
    1,
    0,
    0,
    0,
    ...sec(1, vec([T([V, I32, V], [V, I32]), T([I32], [I32]), T([], []), T([V], [V])])),
    ...sec(3, vec([[0], [1], [2], [3], [1], [2]])),
    ...sec(4, vec([[0x70, 0, 2]])),
    ...sec(5, [1, 0, 1]),
    ...sec(
      6,
      vec([
        [V, 1, ...constant(1), 0x0b],
        [V, 0, ...constant(40), 0x0b],
        [V, 1, 0x23, 1, 0x0b],
      ]),
    ),
    ...sec(
      7,
      vec([
        [...name("m"), 2, 0],
        [...name("swap"), 0, 0],
        [...name("loop"), 0, 1],
        [...name("calls"), 0, 2],
        [...name("choose"), 0, 4],
        [...name("g"), 3, 0],
        [...name("keeps"), 0, 5],
      ]),
    ),
    ...sec(9, vec([[0, 0x41, 0, 0x0b, ...vec([[0], [3]])]])),
    ...sec(
      10,
      vec([
        body([[1, V]], [0x20, 2, 0x22, 3, 0x20, 0, 0x21, 2, 0x20, 1, 0x20, 2, ...v(11), 0, 0, 0x20, 1, 0x41, 1, 0x6a]),
        body(
          [
            [1, V],
            [1, I32],
          ],
          [
            ...constant(3),
            0x21,
            1,
            0x03,
            0x40,
            0x20,
            1,
            0x20,
            1,
            ...v(110),
            0x21,
            1,
            0x20,
            0,
            0x41,
            1,
            0x6b,
            0x22,
            0,
            0x0d,
            0,
            0x0b,
            0x41,
            32,
            0x20,
            1,
            ...v(11),
            0,
            0,
            0x20,
            1,
            ...v(100),
          ],
        ),
        body(
          [[1, V]],
          [
            0x41,
            16,
            0x23,
            0,
            0x41,
            ...leb(48),
            0x23,
            1,
            0x10,
            0,
            0x1a,
            ...v(11),
            0,
            0,
            0x23,
            2,
            0x41,
            1,
            0x11,
            3,
            0,
            0x24,
            0,
          ],
        ),
        body([], [0x20, 0, ...constant(9), ...v(81)]),
        body(
          [],
          [
            0x41,
            0,
            0x02,
            V,
            ...constant(5),
            0x20,
            0,
            0x0d,
            0,
            0x1a,
            ...constant(70),
            0x20,
            0,
            0x45,
            0x04,
            V,
            ...constant(100),
            0x05,
            0x00,
            0x0b,
            ...v(80),
            0x0b,
            ...v(11),
            0,
            0,
            0x02,
            V,
            0x02,
            V,
            ...constant(20),
            0x20,
            0,
            0x0e,
            1,
            0,
            1,
            0x0b,
            ...v(77),
            0x0b,
            ...v(22),
            3,
          ],
        ),
        body(
          [[1, V]],
          [
            0x41,
            ...leb(0),
            0x20,
            0,
            ...constant(50),
            0x22,
            0,
            0x1a,
            ...v(11),
            0,
            ...leb(96),
            0x41,
            0,
            0x20,
            0,
            ...v(11),
            0,
            ...leb(112),
          ],
        ),
      ]),
    ),
  ]);
  const e = new WebAssembly.Instance(new WebAssembly.Module(bytes)).exports;
  const seen = (from, to) => print(new Uint8Array(e.m.buffer).slice(from, to).join());
  print(e.loop(3), e.loop(8));
  seen(32, 48);
  e.calls();
  seen(16, 64);
  e.calls();
  seen(16, 64);
  print([0, 1, 2].map(x => [e.choose(x), new Uint8Array(e.m.buffer).slice(0, 16)].join()).join(" "));
  e.keeps();
  seen(96, 128);
  const t = f => {
    try {
      return f();
    } catch (error) {
      return error.name + ": " + error.message.replace(/ \(evaluating '.*'\)$/s, "");
    }
  };
  print(
    t(() => e.swap()),
    t(() => e.g.value),
    t(() => (e.g.value = 1)),
    t(() => e.g.valueOf()),
    e.swap.length,
  );
}

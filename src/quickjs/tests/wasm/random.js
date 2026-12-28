/**
 * Random modules, the same in every engine: `shell.c` and the stock `bun` run this file and have to print the same lines.
 * An exported import is not called and not named: there the stock `bun` leaves out the conversions that the specification asks for (node.js
 * does them, and so do we).
 * `first`, `count` and `mode` are given in front of it: `run` calls valid modules, `break` asks whether changed bytes are still valid.
 */
globalThis.print ??= (...args) => console.log(args.map(String).join(" "));

let state = 0;
const next = () => {
  state = (state + 0x6d2b79f5) | 0;
  let t = Math.imul(state ^ (state >>> 15), 1 | state);
  t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
  return (t ^ (t >>> 14)) >>> 0;
};
const below = n => next() % n;
const pick = list => list[below(list.length)];
const chance = percent => below(100) < percent;

const I32 = 0x7f;
const I64 = 0x7e;
const F32 = 0x7d;
const F64 = 0x7c;
const FUNC = 0x70;
const EXTERN = 0x6f;
const NUMBERS = [I32, I64, F32, F64];
/** Every call and every round of a loop takes one from the first global, so that nothing runs for long. */
const fuel = [0x23, 0, 0x41, 1, 0x6b, 0x24, 0, 0x23, 0, 0x41, 0, 0x48, 0x04, 0x40, 0x00, 0x0b];

const unsigned = n => {
  const out = [];
  do {
    const byte = n % 128;
    n = Math.floor(n / 128);
    out.push(n ? byte | 128 : byte);
  } while (n);
  return out;
};
const signed = value => {
  let n = BigInt(value);
  const out = [];
  for (;;) {
    const byte = Number(n & 127n);
    n >>= 7n;
    if ((n === 0n && !(byte & 64)) || (n === -1n && byte & 64)) return out.concat(byte);
    out.push(byte | 128);
  }
};
const view = new DataView(new ArrayBuffer(8));
const float = (value, size) => {
  if (size === 4) view.setFloat32(0, value, true);
  else view.setFloat64(0, value, true);
  return Array.from({ length: size }, (_, i) => view.getUint8(i));
};
const text = s => [...unsigned(s.length), ...Array.from(s, c => c.charCodeAt(0))];
const vector = items => [...unsigned(items.length), ...items.flat()];
const section = (id, bytes) => [id, ...unsigned(bytes.length), ...bytes];
const functionType = ({ params, results }) => [0x60, ...vector(params.map(t => [t])), ...vector(results.map(t => [t]))];

const INTS = [
  0, 1, -1, 2, 5, 31, 32, 33, 63, 64, 127, 128, 255, 256, 32767, 32768, -32768, -32769, 65535, 65536, 0x7fffffff,
  -0x80000000, 0x12345678,
];
const LONGS = [
  ...INTS.map(BigInt),
  0xffffffffn,
  0x100000000n,
  0x7fffffffffffffffn,
  -0x8000000000000000n,
  0x123456789abcdefn,
];
const FLOATS = [
  0,
  -0,
  1,
  -1,
  0.5,
  1.5,
  2.5,
  -2.5,
  1e10,
  -1e10,
  3.4e38,
  1e-40,
  Infinity,
  -Infinity,
  NaN,
  2147483647,
  2147483648,
  -2147483649,
  4294967295,
  4294967296,
  9223372036854775807,
  18446744073709551615,
  0.1,
];
const constant = type => {
  if (type === I32) return [0x41, ...signed(chance(30) ? next() | 0 : pick(INTS))];
  if (type === I64)
    return [0x42, ...signed(chance(30) ? BigInt.asIntN(64, (BigInt(next()) << 32n) | BigInt(next())) : pick(LONGS))];
  if (type === F32) return [0x43, ...float(pick(FLOATS), 4)];
  if (type === F64) return [0x44, ...float(chance(20) ? next() / 7 : pick(FLOATS), 8)];
  return [0xd0, type];
};
const range = (from, to) => Array.from({ length: to - from + 1 }, (_, i) => from + i);

const COMPARES = {
  [I32]: range(0x46, 0x4f),
  [I64]: range(0x51, 0x5a),
  [F32]: range(0x5b, 0x60),
  [F64]: range(0x61, 0x66),
};
const UNARY = {
  [I32]: [...range(0x67, 0x69), 0xc0, 0xc1]
    .map(op => [I32, [op]])
    .concat(
      [
        [I32, [0x45]],
        [I64, [0x50]],
        [I64, [0xa7]],
      ],
      range(0xa8, 0xa9).map(op => [F32, [op]]),
      range(0xaa, 0xab).map(op => [F64, [op]]),
      [0, 1].map(op => [F32, [0xfc, op]]),
      [2, 3].map(op => [F64, [0xfc, op]]),
      [[F32, [0xbc], true]],
    ),
  [I64]: [...range(0x79, 0x7b), 0xc2, 0xc3, 0xc4]
    .map(op => [I64, [op]])
    .concat(
      [
        [I32, [0xac]],
        [I32, [0xad]],
      ],
      range(0xae, 0xaf).map(op => [F32, [op]]),
      range(0xb0, 0xb1).map(op => [F64, [op]]),
      [4, 5].map(op => [F32, [0xfc, op]]),
      [6, 7].map(op => [F64, [0xfc, op]]),
      [[F64, [0xbd], true]],
    ),
  [F32]: range(0x8b, 0x91)
    .map(op => [F32, [op]])
    .concat([
      [I32, [0xb2]],
      [I32, [0xb3]],
      [I64, [0xb4]],
      [I64, [0xb5]],
      [F64, [0xb6]],
      [I32, [0xbe]],
    ]),
  [F64]: range(0x99, 0x9f)
    .map(op => [F64, [op]])
    .concat([
      [I32, [0xb7]],
      [I32, [0xb8]],
      [I64, [0xb9]],
      [I64, [0xba]],
      [F32, [0xbb]],
      [I64, [0xbf]],
    ]),
};
const BINARY = {
  [I32]: range(0x6a, 0x78),
  [I64]: range(0x7c, 0x8a),
  [F32]: range(0x92, 0x98),
  [F64]: range(0xa0, 0xa6),
};
const LOADS = {
  [I32]: [
    [0x28, 2],
    [0x2c, 0],
    [0x2d, 0],
    [0x2e, 1],
    [0x2f, 1],
  ],
  [I64]: [
    [0x29, 3],
    [0x30, 0],
    [0x31, 0],
    [0x32, 1],
    [0x33, 1],
    [0x34, 2],
    [0x35, 2],
  ],
  [F32]: [[0x2a, 2]],
  [F64]: [[0x2b, 3]],
};
const STORES = {
  [I32]: [
    [0x36, 2],
    [0x3a, 0],
    [0x3b, 1],
  ],
  [I64]: [
    [0x37, 3],
    [0x3c, 0],
    [0x3d, 1],
    [0x3e, 2],
  ],
  [F32]: [[0x38, 2]],
  [F64]: [[0x39, 3]],
};

function makeModule() {
  const types = [{ params: [], results: [] }];
  const typeOf = type => {
    const found = types.findIndex(
      t => String(t.params) === String(type.params) && String(t.results) === String(type.results),
    );
    if (found >= 0 && chance(80)) return found;
    return types.push(type) - 1;
  };
  const some = (most, list = NUMBERS) => Array.from({ length: below(most + 1) }, () => pick(list));
  const importCount = below(3);
  const functions = [];
  for (let i = 0; i < importCount; i++) functions.push({ params: some(3), results: some(2), imported: true });
  const own = 2 + below(6);
  for (let i = 0; i < own; i++)
    functions.push({
      params: some(4, chance(10) ? [...NUMBERS, FUNC, EXTERN] : NUMBERS),
      results: some(chance(20) ? 4 : 1),
    });
  functions.forEach(f => (f.type = typeOf(f)));

  const globals = [{ type: I32, mutable: true, init: [0x41, ...signed(400)] }];
  for (let i = below(6); i > 0; i--) {
    const type = pick(NUMBERS);
    const before = globals.findIndex(g => g.type === type && !g.mutable);
    globals.push({ type, mutable: chance(70), init: before >= 0 && chance(30) ? [0x23, before] : constant(type) });
  }
  const hasMemory = chance(85);
  const tableSize = 4 + below(8);

  const body = f => {
    const locals = [...f.params];
    const extra = Array.from({ length: below(6) }, () => pick(NUMBERS));
    locals.push(...extra);
    const temporary = {};
    for (const type of [F32, F64]) {
      temporary[type] = locals.length;
      locals.push(type);
      extra.push(type);
    }
    const labels = [];
    let budget = 150;

    /** A NaN has the same bits in every engine only after this. */
    const plain = (type, code) => {
      const t = unsigned(temporary[type]);
      return [
        ...code,
        0x21,
        ...t,
        ...(type === F32 ? [0x43, 0, 0, 0xc0, 0x7f] : [0x44, 0, 0, 0, 0, 0, 0, 0xf8, 0x7f]),
        0x20,
        ...t,
        0x20,
        ...t,
        0x20,
        ...t,
        type === F32 ? 0x5c : 0x62,
        0x1b,
      ];
    };
    const values = (list, depth) => list.flatMap(type => value(type, depth));
    const address = depth =>
      chance(85) ? [...value(I32, depth), 0x41, ...signed(pick([255, 4095, 65535])), 0x71] : value(I32, depth);
    const offset = () =>
      unsigned(pick([0, 0, 1, 7, 100, 65535, 65536, 70000, 4294967295].slice(0, chance(90) ? 5 : 9)));
    const block = (results, depth, kind) => {
      const params = chance(20) ? some(2) : [];
      const type =
        params.length || results.length > 1
          ? signed(typeOf({ params, results }))
          : results.length
            ? [results[0]]
            : [0x40];
      const start = [...values(params, depth - 1)];
      const inside = (label, code) => {
        labels.push(label);
        const made = code();
        labels.pop();
        return made;
      };
      const drops = params.map(() => 0x1a);
      if (kind === "if") {
        const condition = value(I32, depth - 1);
        const then = inside(results, () => [
          ...drops,
          ...statements(below(3), depth - 1),
          ...values(results, depth - 1),
        ]);
        if (!results.length && !params.length && chance(40))
          return [...start, ...condition, 0x04, ...type, ...then, 0x0b];
        return [
          ...start,
          ...condition,
          0x04,
          ...type,
          ...then,
          0x05,
          ...inside(results, () => [...drops, ...statements(below(3), depth - 1), ...values(results, depth - 1)]),
          0x0b,
        ];
      }
      if (kind === "loop") {
        const again = inside(params, () => {
          const code = [...drops, ...fuel, ...statements(1 + below(3), depth - 1)];
          code.push(...values(params, 1), ...value(I32, 2), 0x0d, 0, ...drops);
          return [...code, ...values(results, depth - 1)];
        });
        return [...start, 0x03, ...type, ...again, 0x0b];
      }
      return [
        ...start,
        0x02,
        ...type,
        ...inside(results, () => [...drops, ...statements(1 + below(3), depth - 1), ...values(results, depth - 1)]),
        0x0b,
      ];
    };
    const call = (target, depth) => {
      const index = functions.indexOf(target);
      return [...values(target.params, depth - 1), 0x10, ...unsigned(index)];
    };
    const callable = results =>
      functions.filter((g, i) => (g.imported || i < functions.indexOf(f)) && String(g.results) === String(results));

    function value(type, depth) {
      if (type === FUNC) return chance(50) ? [0xd0, FUNC] : [0xd2, ...unsigned(below(functions.length))];
      const known = locals.map((t, i) => [t, i]).filter(([t]) => t === type);
      if (type === EXTERN) return known.length ? [0x20, ...unsigned(pick(known)[1])] : [0xd0, EXTERN];
      if (--budget < 0 || depth <= 0 || chance(20)) {
        if (known.length && chance(65)) return [0x20, ...unsigned(pick(known)[1])];
        const global = globals.map((g, i) => [g.type, i]).filter(([t]) => t === type);
        return global.length && chance(30) ? [0x23, ...unsigned(pick(global)[1])] : constant(type);
      }
      const kind = below(100);
      if (kind < 40) {
        const op = pick(BINARY[type]);
        if (op === 0x98 || op === 0xa6) return [...value(type, depth - 1), ...plain(type, value(type, depth - 1)), op];
        return [...value(type, depth - 1), ...(chance(35) ? constant(type) : value(type, depth - 1)), op];
      }
      if (kind < 60) {
        const [from, op, observes] = pick(UNARY[type]);
        const code = value(from, depth - 1);
        return [...(observes ? plain(from, code) : code), ...op];
      }
      if (kind < 68 && type === I32) {
        const from = pick(NUMBERS);
        return [...value(from, depth - 1), ...value(from, depth - 1), pick(COMPARES[from])];
      }
      if (kind < 74 && hasMemory) {
        const [op, align] = pick(LOADS[type]);
        return [...address(depth - 1), op, below(align + 1), ...offset()];
      }
      if (kind < 80)
        return [
          ...value(type, depth - 1),
          ...value(type, depth - 1),
          ...value(I32, depth - 1),
          ...(chance(50) ? [0x1b] : [0x1c, 1, type]),
        ];
      if (kind < 85 && known.length) return [...value(type, depth - 1), 0x22, ...unsigned(pick(known)[1])];
      if (kind < 90) return block([type], depth, pick(["block", "if", "loop"]));
      if (kind < 94) {
        const targets = callable([type]);
        if (targets.length) return call(pick(targets), depth);
      }
      if (kind < 96 && type === I32)
        return pick([
          [0xfc, 16, 0],
          [...value(FUNC, 1), 0xd1],
          ...(hasMemory
            ? [
                [0x3f, 0],
                [0x41, 1, 0x40, 0],
              ]
            : [[0xfc, 16, 0]]),
        ]);
      if (kind < 98) {
        const label = labels.map((l, i) => [l, labels.length - 1 - i]).filter(([l]) => l.length === 1 && l[0] === type);
        if (label.length)
          return [...value(type, depth - 1), ...value(I32, depth - 1), 0x0d, ...unsigned(pick(label)[1])];
      }
      return [...value(type, depth - 1), ...statement(depth - 1)];
    }

    function statement(depth) {
      if (--budget < 0) return [0x01];
      const kind = below(100);
      if (kind < 30) {
        const i = below(locals.length);
        if (locals[i] === FUNC || locals[i] === EXTERN) return [0x01];
        return [...value(locals[i], depth), 0x21, ...unsigned(i)];
      }
      if (kind < 40) {
        const i = below(globals.length);
        if (!i || !globals[i].mutable) return [0x01];
        const code = value(globals[i].type, depth);
        return [
          ...(globals[i].type === F32 || globals[i].type === F64 ? plain(globals[i].type, code) : code),
          0x24,
          ...unsigned(i),
        ];
      }
      if (kind < 52 && hasMemory) {
        const type = pick(NUMBERS);
        const [op, align] = pick(STORES[type]);
        const code = value(type, depth);
        return [
          ...address(depth),
          ...(type === F32 || type === F64 ? plain(type, code) : code),
          op,
          below(align + 1),
          ...offset(),
        ];
      }
      if (kind < 72 && depth > 0) return block([], depth, pick(["block", "if", "loop"]));
      if (kind < 78) {
        const target = pick(functions.filter((g, i) => g.imported || i < functions.indexOf(f)));
        if (target) return [...call(target, depth), ...target.results.map(() => 0x1a)];
      }
      if (kind < 82) {
        const target = pick(functions.filter((g, i) => g.imported || i <= functions.indexOf(f)));
        if (target)
          return [
            ...values(target.params, depth),
            ...(chance(70) ? [0x41, below(tableSize)] : value(I32, 1)),
            0x11,
            ...unsigned(target.type),
            0,
            ...target.results.map(() => 0x1a),
          ];
      }
      if (kind < 88 && labels.length) {
        const at = below(labels.length);
        const label = labels[labels.length - 1 - at];
        if (chance(60))
          return [...values(label, depth), ...value(I32, depth), 0x0d, ...unsigned(at), ...label.map(() => 0x1a)];
        const same = labels
          .map((l, i) => [String(l), labels.length - 1 - i])
          .filter(([l]) => l === String(label))
          .map(([, i]) => i);
        const skips = [0x41, below(2), 0x0d, 0];
        return [0x02, 0x40, ...skips, ...table(same, at, label, depth), 0x0b];
      }
      if (kind < 91 && hasMemory) {
        const size = [0x41, ...signed(below(300))];
        return pick([
          [...address(depth), ...value(I32, depth), ...size, 0xfc, 11, 0],
          [...address(depth), ...address(depth), ...size, 0xfc, 10, 0, 0],
          [...address(1), 0x41, below(12), 0x41, below(12), 0xfc, 8, 1, 0],
          ...(chance(20) ? [[0xfc, 9, 1]] : []),
        ]);
      }
      if (kind < 94) {
        const place = [0x41, below(tableSize + 1)];
        return pick([
          [...place, ...value(FUNC, 1), 0x26, 0],
          [...place, 0x25, 0, 0x1a],
          [...value(FUNC, 1), 0x41, 1, 0xfc, 15, 0, 0x1a],
          [...place, ...value(FUNC, 1), 0x41, below(3), 0xfc, 17, 0],
          [...place, 0x41, below(3), 0x41, below(3), 0xfc, 12, 1, 0],
          [...place, 0x41, below(3), 0x41, below(3), 0xfc, 14, 0, 0],
        ]);
      }
      if (kind < 95) {
        labels.push([]);
        const condition = value(I32, depth);
        const code = [...values(f.results, depth), 0x0f, ...(chance(50) ? [...value(pick(NUMBERS), 1), 0x1a] : [])];
        labels.pop();
        return [0x02, 0x40, ...condition, 0x0d, 0, ...code, 0x0b];
      }
      if (kind < 96 && chance(20)) return [...value(I32, depth), 0x04, 0x40, 0x00, 0x1a, 0x6a, 0x1a, 0x0b];
      const type = pick(NUMBERS);
      return [...value(type, depth), 0x1a];
    }
    /** A `br_table` inside of a block that stands around it. `at` and `same` are counted without that block. */
    function table(same, at, label, depth) {
      labels.push([]);
      const made = [
        ...values(label, depth),
        ...value(I32, depth),
        0x0e,
        ...vector(Array.from({ length: below(5) }, () => unsigned(pick(same) + 1))),
        ...unsigned(at + 1),
      ];
      labels.pop();
      return made;
    }
    function statements(count, depth) {
      return Array.from({ length: count }, () => statement(depth)).flat();
    }

    const code = [...fuel, ...statements(1 + below(6), 4), ...values(f.results, 4), 0x0b];
    const made = [...vector(extra.map(type => [1, type])), ...code];
    return [...unsigned(made.length), ...made];
  };

  const bodies = functions.filter(f => !f.imported).map(body);
  const parts = [section(1, vector(types.map(functionType)))];
  if (importCount)
    parts.push(
      section(
        2,
        vector(
          functions.slice(0, importCount).map((f, i) => [...text("host"), ...text("f" + i), 0, ...unsigned(f.type)]),
        ),
      ),
    );
  parts.push(section(3, vector(functions.slice(importCount).map(f => unsigned(f.type)))));
  parts.push(section(4, vector([[FUNC, 1, tableSize, tableSize + 3]])));
  if (hasMemory) parts.push(section(5, vector([[1, 1, 3]])));
  parts.push(section(6, vector(globals.map(g => [g.type, g.mutable ? 1 : 0, ...g.init, 0x0b]))));
  const exported = functions.map((f, i) => [...text("f" + i), 0, ...unsigned(i)]);
  globals.forEach((g, i) => i % 2 === 0 && exported.push([...text("g" + i), 3, ...unsigned(i)]));
  if (hasMemory) exported.push([...text("memory"), 2, 0]);
  exported.push([...text("table"), 1, 0]);
  parts.push(section(7, vector(exported)));
  const filled = Array.from({ length: tableSize - 1 }, () => unsigned(below(functions.length)));
  parts.push(
    section(
      9,
      vector([
        [0, 0x41, 0, 0x0b, ...vector(filled)],
        [1, 0, ...vector([[0], unsigned(functions.length - 1)])],
      ]),
    ),
  );
  if (hasMemory) parts.push(section(12, [2]));
  parts.push(section(10, vector(bodies)));
  if (hasMemory)
    parts.push(
      section(
        11,
        vector([
          [0, 0x41, 16, 0x0b, ...vector(range(1, 40).map(n => [n * 6]))],
          [1, ...vector(range(1, 8).map(n => [n]))],
        ]),
      ),
    );
  return { bytes: new Uint8Array([0, 0x61, 0x73, 0x6d, 1, 0, 0, 0, ...parts.flat()]), functions, importCount };
}

let imported = 0;
const show = value =>
  typeof value === "bigint"
    ? value + "n"
    : Object.is(value, -0)
      ? "-0"
      : typeof value === "function"
        ? Number(value.name) < imported
          ? "import"
          : "function " + value.name
        : Array.isArray(value)
          ? "[" + value.map(show) + "]"
          : String(value);
const plainText = error => error.name + ": " + error.message.replace(/ \(evaluating '.*'\)$/s, "");
const argument = type =>
  type === I32
    ? pick(INTS)
    : type === I64
      ? pick(LONGS)
      : type === FUNC
        ? null
        : type === EXTERN
          ? "text"
          : pick(FLOATS);

for (let seed = first; seed < first + count; seed++) {
  state = Math.imul(seed, 0x9e3779b1);
  const { bytes, functions, importCount } = makeModule();
  if (mode === "break") {
    const verdicts = [];
    for (let i = 0; i < 40; i++) {
      const changed = bytes.slice(0, chance(5) ? below(bytes.length) : bytes.length);
      for (let n = 1 + below(3); n > 0 && changed.length; n--)
        changed[below(changed.length)] = chance(50)
          ? next()
          : pick([0, 1, 0x0b, 0x7f, 0x7e, 0x7d, 0x7c, 0x20, 0x40, 0x70]);
      try {
        new WebAssembly.Module(changed);
        verdicts.push("valid");
      } catch (error) {
        verdicts.push(/not supported/.test(error.message) ? "unsupported" : error.name);
      }
    }
    print(seed, verdicts.join(" "));
    continue;
  }
  const lines = [];
  imported = importCount;
  try {
    let calls = 0;
    const host = {};
    functions.slice(0, importCount).forEach((f, i) => {
      host["f" + i] = (...args) => {
        if (calls++ < 20) lines.push("host " + i + " " + args.map(show));
        if (calls % 17 === 16) throw new Error("from the host");
        const results = f.results.map((type, n) => argumentAt(type, calls + n));
        return results.length > 1 ? results : results[0];
      };
    });
    const argumentAt = (type, n) =>
      type === I32 ? INTS[n % INTS.length] : type === I64 ? LONGS[n % LONGS.length] : FLOATS[n % FLOATS.length];
    const { exports } = new WebAssembly.Instance(new WebAssembly.Module(bytes), { host });
    for (let round = 0; round < 3; round++) {
      functions.forEach((f, i) => {
        if (f.imported) return;
        exports.g0.value = 400;
        const args = f.params.map(argument);
        let result;
        try {
          result = show(exports["f" + i](...args));
        } catch (error) {
          result = plainText(error);
        }
        lines.push("f" + i + "(" + args.map(show) + ") = " + result);
      });
    }
    if (exports.memory) {
      let hash = 0;
      for (const byte of new Uint8Array(exports.memory.buffer)) hash = Math.imul(hash ^ byte, 16777619) + 1;
      lines.push("memory " + exports.memory.buffer.byteLength + " " + hash);
    }
    for (const name of Object.keys(exports)) if (name[0] === "g") lines.push(name + " " + show(exports[name].value));
    lines.push("table " + Array.from({ length: exports.table.length }, (_, i) => show(exports.table.get(i))));
  } catch (error) {
    lines.push("module: " + (error instanceof WebAssembly.CompileError ? error.name : plainText(error)));
  }
  print(seed + "\n  " + lines.join("\n  "));
}

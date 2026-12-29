/**
 * Runs the tests of the specification of WebAssembly (`.wast`): turns the modules in them from text into bytes and checks what they claim.
 * `runWast(text)` gives how many claims hold, those that do not, and those that nobody here can check. Everything stands in this file, so it runs in
 * every engine: what fails in the stock `bun` and in node.js as well is a mistake of this file, or of theirs.
 *
 * A claim is checked inside of WebAssembly, by a small module that calls the function with the bits of the arguments and compares the bits of the
 * results: JavaScript would lose those of a NaN and has no vectors at all.
 *
 * A file may also be one module without the word for it.
 *
 * Not checked is `assert_malformed` of a module in quotes. That is about the text format, which no engine here reads.
 */
const { runWast, assemble } = (() => {
  const TYPES = { i32: 0x7f, i64: 0x7e, f32: 0x7d, f64: 0x7c, v128: 0x7b, funcref: 0x70, externref: 0x6f };
  const HEAPS = { func: 0x70, extern: 0x6f };

  /** A list is an array, a word a string, a text `{ bytes }`. Each character of the source is one byte. */
  function read(source) {
    let at = 0;
    const fail = why => {
      throw new SyntaxError(why + " at " + at);
    };
    const text = () => {
      const bytes = [];
      for (at++; source[at] !== '"'; at++) {
        if (at >= source.length) fail("a text without an end");
        if (source[at] !== "\\") {
          bytes.push(source.charCodeAt(at));
          continue;
        }
        const next = source[++at];
        const simple = { n: 10, t: 9, r: 13, '"': 34, "'": 39, "\\": 92 }[next];
        if (simple !== undefined) bytes.push(simple);
        else if (next === "u") {
          const end = source.indexOf("}", at);
          const code = parseInt(source.slice(at + 2, end).replace(/_/g, ""), 16);
          if (code < 0x80) bytes.push(code);
          else if (code < 0x800) bytes.push(0xc0 | (code >> 6), 0x80 | (code & 63));
          else if (code < 0x10000) bytes.push(0xe0 | (code >> 12), 0x80 | ((code >> 6) & 63), 0x80 | (code & 63));
          else
            bytes.push(0xf0 | (code >> 18), 0x80 | ((code >> 12) & 63), 0x80 | ((code >> 6) & 63), 0x80 | (code & 63));
          at = end;
        } else {
          bytes.push(parseInt(source.slice(at, at + 2), 16));
          at++;
        }
      }
      at++;
      return { bytes };
    };
    const list = () => {
      const items = [];
      for (;;) {
        const c = source[at];
        if (c === undefined || c === ")") return items;
        if (c === ";" && source[at + 1] === ";") {
          while (at < source.length && source[at] !== "\n" && source[at] !== "\r") at++;
        } else if (c === "(" && source[at + 1] === ";") {
          let depth = 0;
          do {
            if (at >= source.length) fail("a comment without an end");
            if (source[at] === "(" && source[at + 1] === ";") {
              depth++;
              at += 2;
            } else if (source[at] === ";" && source[at + 1] === ")") {
              depth--;
              at += 2;
            } else at++;
          } while (depth);
        } else if (c === "(") {
          at++;
          items.push(list());
          if (source[at] !== ")") fail("a list without an end");
          at++;
        } else if (c === '"') {
          items.push(text());
        } else if (c <= " ") {
          at++;
        } else {
          const from = at;
          while (at < source.length && !/[\s()";]/.test(source[at])) at++;
          if (at === from) at++;
          items.push(source.slice(from, at));
        }
      }
    };
    const items = list();
    if (at < source.length) fail("a bracket too many");
    return items;
  }

  const unsigned = value => {
    let n = BigInt(value);
    const out = [];
    do {
      const byte = Number(n & 127n);
      n >>= 7n;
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
  const vector = items => [...unsigned(items.length), ...items.flat()];
  const section = (id, bytes) => [id, ...unsigned(bytes.length), ...bytes];
  const little = (value, size) =>
    Array.from({ length: size }, (_, i) => Number((BigInt(value) >> BigInt(8 * i)) & 255n));

  const integer = (word, bits) => {
    const plain = word.replace(/_/g, "");
    const negative = plain[0] === "-";
    const value = BigInt(plain.replace(/^[+-]/, ""));
    return BigInt.asUintN(bits, negative ? -value : value);
  };
  /** The bits of a float, rounded once from the exact number. */
  const float = (word, bits) => {
    const digits = bits === 32 ? 23n : 52n;
    const bias = bits === 32 ? 127n : 1023n;
    const top = 2n * bias + 1n;
    const plain = word.replace(/_/g, "");
    const sign = plain[0] === "-" ? 1n << BigInt(bits - 1) : 0n;
    const body = plain.replace(/^[+-]/, "").toLowerCase();
    if (body === "inf") return sign | (top << digits);
    if (body === "nan" || body === "nan:canonical" || body === "nan:arithmetic")
      return sign | (top << digits) | (1n << (digits - 1n));
    if (body.startsWith("nan:0x")) return sign | (top << digits) | BigInt(body.slice(4));
    const isHex = body.startsWith("0x");
    const [, whole, , fraction = "", , exponent = "0"] = (
      isHex ? /^0x([0-9a-f]*)(\.([0-9a-f]*))?(p([+-]?\d+))?$/ : /^(\d*)(\.(\d*))?(e([+-]?\d+))?$/
    ).exec(body);
    let over = BigInt((isHex ? "0x" : "") + (whole + fraction || "0"));
    let under = 1n;
    const shift = BigInt(exponent) - (isHex ? 4n : 1n) * BigInt(fraction.length);
    const base = isHex ? 2n : 10n;
    if (shift >= 0n) over *= base ** shift;
    else under = base ** -shift;
    if (over === 0n) return sign;
    const width = n => BigInt(n.toString(2).length);
    let power = width(over) - width(under);
    if (power >= 0n ? over < under << power : over << -power < under) power--;
    if (power < 1n - bias) power = 1n - bias;
    const scale = digits - power;
    const n = scale >= 0n ? over << scale : over;
    const d = scale >= 0n ? under : under << -scale;
    let mantissa = n / d;
    const rest = (n % d) * 2n;
    if (rest > d || (rest === d && mantissa & 1n)) mantissa++;
    let value = ((power + bias - 1n) << digits) + mantissa;
    if (value > top << digits) value = top << digits;
    return sign | value;
  };

  /** What stands behind the name of an instruction, by its kind. */
  const CODES = {};
  const name = (from, names, kind, prefix) =>
    names
      .split(" ")
      .forEach(
        (n, i) => n !== "_" && (CODES[n] = { code: prefix ? [prefix, ...unsigned(from + i)] : [from + i], kind }),
      );
  name(0x00, "unreachable nop", "");
  name(0x0c, "br br_if", "label");
  name(0x0e, "br_table", "labels");
  name(0x0f, "return", "");
  name(0x10, "call", "func");
  name(0x11, "call_indirect", "indirect");
  name(0x1a, "drop", "");
  name(0x1b, "select", "select");
  name(0x20, "local.get local.set local.tee", "local");
  name(0x23, "global.get global.set", "global");
  name(0x25, "table.get table.set", "table");
  name(
    0x28,
    "i32.load i64.load f32.load f64.load i32.load8_s i32.load8_u i32.load16_s i32.load16_u i64.load8_s i64.load8_u i64.load16_s i64.load16_u i64.load32_s i64.load32_u i32.store i64.store f32.store f64.store i32.store8 i32.store16 i64.store8 i64.store16 i64.store32",
    "memory",
  );
  name(0x3f, "memory.size memory.grow", "zero");
  name(0x41, "i32.const i64.const f32.const f64.const", "constant");
  const compares = "eq ne lt_s lt_u gt_s gt_u le_s le_u ge_s ge_u".split(" ");
  const on = (type, names) => names.map(n => type + "." + n).join(" ");
  name(0x45, on("i32", ["eqz", ...compares]), "");
  name(0x50, on("i64", ["eqz", ...compares]), "");
  name(0x5b, on("f32", ["eq", "ne", "lt", "gt", "le", "ge"]), "");
  name(0x61, on("f64", ["eq", "ne", "lt", "gt", "le", "ge"]), "");
  const integers = "clz ctz popcnt add sub mul div_s div_u rem_s rem_u and or xor shl shr_s shr_u rotl rotr".split(" ");
  name(0x67, on("i32", integers), "");
  name(0x79, on("i64", integers), "");
  const floats = "abs neg ceil floor trunc nearest sqrt add sub mul div min max copysign".split(" ");
  name(0x8b, on("f32", floats), "");
  name(0x99, on("f64", floats), "");
  name(
    0xa7,
    "i32.wrap_i64 i32.trunc_f32_s i32.trunc_f32_u i32.trunc_f64_s i32.trunc_f64_u i64.extend_i32_s i64.extend_i32_u i64.trunc_f32_s i64.trunc_f32_u i64.trunc_f64_s i64.trunc_f64_u f32.convert_i32_s f32.convert_i32_u f32.convert_i64_s f32.convert_i64_u f32.demote_f64 f64.convert_i32_s f64.convert_i32_u f64.convert_i64_s f64.convert_i64_u f64.promote_f32 i32.reinterpret_f32 i64.reinterpret_f64 f32.reinterpret_i32 f64.reinterpret_i64 i32.extend8_s i32.extend16_s i64.extend8_s i64.extend16_s i64.extend32_s",
    "",
  );
  name(0xd0, "ref.null", "heap");
  name(0xd1, "ref.is_null", "");
  name(0xd2, "ref.func", "func");
  name(
    0,
    "i32.trunc_sat_f32_s i32.trunc_sat_f32_u i32.trunc_sat_f64_s i32.trunc_sat_f64_u i64.trunc_sat_f32_s i64.trunc_sat_f32_u i64.trunc_sat_f64_s i64.trunc_sat_f64_u",
    "",
    0xfc,
  );
  name(8, "memory.init", "init", 0xfc);
  name(9, "data.drop", "data", 0xfc);
  name(10, "memory.copy", "zeros", 0xfc);
  name(11, "memory.fill", "zero", 0xfc);
  name(12, "table.init", "elements", 0xfc);
  name(13, "elem.drop", "elem", 0xfc);
  name(14, "table.copy", "tables", 0xfc);
  name(15, "table.grow table.size table.fill", "table", 0xfc);
  name(
    0,
    "v128.load v128.load8x8_s v128.load8x8_u v128.load16x4_s v128.load16x4_u v128.load32x2_s v128.load32x2_u v128.load8_splat v128.load16_splat v128.load32_splat v128.load64_splat v128.store",
    "memory",
    0xfd,
  );
  name(12, "v128.const", "vector", 0xfd);
  name(13, "i8x16.shuffle", "shuffle", 0xfd);
  name(14, "i8x16.swizzle i8x16.splat i16x8.splat i32x4.splat i64x2.splat f32x4.splat f64x2.splat", "", 0xfd);
  name(
    21,
    "i8x16.extract_lane_s i8x16.extract_lane_u i8x16.replace_lane i16x8.extract_lane_s i16x8.extract_lane_u i16x8.replace_lane i32x4.extract_lane i32x4.replace_lane i64x2.extract_lane i64x2.replace_lane f32x4.extract_lane f32x4.replace_lane f64x2.extract_lane f64x2.replace_lane",
    "lane",
    0xfd,
  );
  name(35, on("i8x16", compares) + " " + on("i16x8", compares) + " " + on("i32x4", compares), "", 0xfd);
  name(
    65,
    on("f32x4", ["eq", "ne", "lt", "gt", "le", "ge"]) +
      " " +
      on("f64x2", ["eq", "ne", "lt", "gt", "le", "ge"]) +
      " v128.not v128.and v128.andnot v128.or v128.xor v128.bitselect v128.any_true",
    "",
    0xfd,
  );
  name(
    84,
    "v128.load8_lane v128.load16_lane v128.load32_lane v128.load64_lane v128.store8_lane v128.store16_lane v128.store32_lane v128.store64_lane",
    "memory lane",
    0xfd,
  );
  name(92, "v128.load32_zero v128.load64_zero", "memory", 0xfd);
  name(
    94,
    "f32x4.demote_f64x2_zero f64x2.promote_low_f32x4 i8x16.abs i8x16.neg i8x16.popcnt i8x16.all_true i8x16.bitmask i8x16.narrow_i16x8_s i8x16.narrow_i16x8_u f32x4.ceil f32x4.floor f32x4.trunc f32x4.nearest i8x16.shl i8x16.shr_s i8x16.shr_u i8x16.add i8x16.add_sat_s i8x16.add_sat_u i8x16.sub i8x16.sub_sat_s i8x16.sub_sat_u f64x2.ceil f64x2.floor i8x16.min_s i8x16.min_u i8x16.max_s i8x16.max_u f64x2.trunc i8x16.avgr_u i16x8.extadd_pairwise_i8x16_s i16x8.extadd_pairwise_i8x16_u i32x4.extadd_pairwise_i16x8_s i32x4.extadd_pairwise_i16x8_u",
    "",
    0xfd,
  );
  name(
    128,
    "i16x8.abs i16x8.neg i16x8.q15mulr_sat_s i16x8.all_true i16x8.bitmask i16x8.narrow_i32x4_s i16x8.narrow_i32x4_u i16x8.extend_low_i8x16_s i16x8.extend_high_i8x16_s i16x8.extend_low_i8x16_u i16x8.extend_high_i8x16_u i16x8.shl i16x8.shr_s i16x8.shr_u i16x8.add i16x8.add_sat_s i16x8.add_sat_u i16x8.sub i16x8.sub_sat_s i16x8.sub_sat_u f64x2.nearest i16x8.mul i16x8.min_s i16x8.min_u i16x8.max_s i16x8.max_u _ i16x8.avgr_u i16x8.extmul_low_i8x16_s i16x8.extmul_high_i8x16_s i16x8.extmul_low_i8x16_u i16x8.extmul_high_i8x16_u",
    "",
    0xfd,
  );
  name(
    160,
    "i32x4.abs i32x4.neg _ i32x4.all_true i32x4.bitmask _ _ i32x4.extend_low_i16x8_s i32x4.extend_high_i16x8_s i32x4.extend_low_i16x8_u i32x4.extend_high_i16x8_u i32x4.shl i32x4.shr_s i32x4.shr_u i32x4.add _ _ i32x4.sub _ _ _ i32x4.mul i32x4.min_s i32x4.min_u i32x4.max_s i32x4.max_u i32x4.dot_i16x8_s _ i32x4.extmul_low_i16x8_s i32x4.extmul_high_i16x8_s i32x4.extmul_low_i16x8_u i32x4.extmul_high_i16x8_u",
    "",
    0xfd,
  );
  name(
    192,
    "i64x2.abs i64x2.neg _ i64x2.all_true i64x2.bitmask _ _ i64x2.extend_low_i32x4_s i64x2.extend_high_i32x4_s i64x2.extend_low_i32x4_u i64x2.extend_high_i32x4_u i64x2.shl i64x2.shr_s i64x2.shr_u i64x2.add _ _ i64x2.sub _ _ _ i64x2.mul i64x2.eq i64x2.ne i64x2.lt_s i64x2.gt_s i64x2.le_s i64x2.ge_s i64x2.extmul_low_i32x4_s i64x2.extmul_high_i32x4_s i64x2.extmul_low_i32x4_u i64x2.extmul_high_i32x4_u",
    "",
    0xfd,
  );
  name(
    224,
    "f32x4.abs f32x4.neg _ f32x4.sqrt f32x4.add f32x4.sub f32x4.mul f32x4.div f32x4.min f32x4.max f32x4.pmin f32x4.pmax f64x2.abs f64x2.neg _ f64x2.sqrt f64x2.add f64x2.sub f64x2.mul f64x2.div f64x2.min f64x2.max f64x2.pmin f64x2.pmax i32x4.trunc_sat_f32x4_s i32x4.trunc_sat_f32x4_u f32x4.convert_i32x4_s f32x4.convert_i32x4_u i32x4.trunc_sat_f64x2_s_zero i32x4.trunc_sat_f64x2_u_zero f64x2.convert_low_i32x4_s f64x2.convert_low_i32x4_u",
    "",
    0xfd,
  );
  /** How large an access is, for its alignment where none is named. */
  const accessSize = n => {
    const lanes = /load(\d+)x(\d+)/.exec(n);
    if (lanes) return 8;
    const bits = /(?:load|store)(\d+)/.exec(n);
    return bits
      ? bits[1] / 8
      : n.startsWith("v128")
        ? 16
        : TYPES[n.slice(0, 3)] === 0x7f || n.startsWith("f32")
          ? 4
          : 8;
  };
  /** The bits and the size of each lane of a `v128.const` and the words behind it. */
  const lanesOf = (shape, words) => {
    const [, kind, bits, count] = /^([if])(\d+)x(\d+)$/.exec(shape);
    return words.slice(0, Number(count)).map(word => ({
      word,
      size: bits / 8,
      bits: kind === "f" ? float(word, Number(bits)) : integer(word, Number(bits)),
    }));
  };

  /** The bytes of a module out of its fields. */
  function assemble(fields) {
    if (typeof fields[0] === "string" && fields[0][0] === "$") fields = fields.slice(1);
    const types = [];
    const typeNames = {};
    const spaces = { func: [], table: [], memory: [], global: [], elem: [], data: [] };
    const names = { func: {}, table: {}, memory: {}, global: {}, elem: {}, data: {} };
    const imports = [];
    const exports = [];
    const later = [];
    let start;

    const isId = word => typeof word === "string" && word[0] === "$";
    const isList = (item, head) => Array.isArray(item) && item[0] === head;
    const typeCode = word => {
      if (!(word in TYPES)) throw new SyntaxError("no type: " + word);
      return TYPES[word];
    };
    const look = (map, word) => {
      if (isId(word)) {
        if (!(word in map)) throw new SyntaxError("no such name: " + word);
        return map[word];
      }
      return Number(integer(word, 32));
    };
    const same = (a, b) => String(a.params) === String(b.params) && String(a.results) === String(b.results);
    const declared = (items, i) => {
      const type = { params: [], results: [], names: {} };
      for (; isList(items[i], "param"); i++) {
        if (isId(items[i][1])) {
          type.names[items[i][1]] = type.params.length;
          type.params.push(typeCode(items[i][2]));
        } else type.params.push(...items[i].slice(1).map(typeCode));
      }
      for (; isList(items[i], "result"); i++) type.results.push(...items[i].slice(1).map(typeCode));
      return [type, i];
    };
    const typeUse = (items, i) => {
      let index;
      if (isList(items[i], "type")) index = look(typeNames, items[i++][1]);
      const [type, next] = declared(items, i);
      if (index === undefined) {
        index = types.findIndex(t => same(t, type));
        if (index < 0) index = types.push(type) - 1;
      } else if (next === i && types[index]) {
        type.params = types[index].params;
        type.results = types[index].results;
      }
      return [{ index, ...type }, next];
    };
    const limits = (items, i) => {
      const least = integer(items[i++], 64);
      const hasMost = typeof items[i] === "string" && /^[0-9]/.test(items[i]);
      return [hasMost ? [1, ...unsigned(least), ...unsigned(integer(items[i++], 64))] : [0, ...unsigned(least)], i];
    };
    const globalType = item => (isList(item, "mut") ? [typeCode(item[1]), 1] : [typeCode(item), 0]);
    const add = (space, id, entry) => {
      const index = spaces[space].push(entry) - 1;
      if (id) {
        if (id in names[space]) throw new SyntaxError("a name twice: " + id);
        names[space][id] = index;
      }
      return index;
    };

    const code = (items, scope) => {
      const out = [];
      const labels = scope.labels;
      let i = 0;
      const blockType = (list, at) => {
        const [type, next] = isList(list[at], "type")
          ? typeUse(list, at)
          : (() => {
              const [plain, after] = declared(list, at);
              if (!plain.params.length && plain.results.length < 2)
                return [{ short: plain.results.length ? plain.results : [0x40] }, after];
              return typeUse(list, at);
            })();
        return [type.short ?? signed(type.index), next];
      };
      const label = word => {
        if (!isId(word)) return Number(integer(word, 32));
        const at = labels.lastIndexOf(word);
        if (at < 0) throw new SyntaxError("no such label: " + word);
        return labels.length - 1 - at;
      };
      const isIndex = word => typeof word === "string" && /^(\$|[0-9])/.test(word);
      /** Writes the instruction `n`, whose operands follow in `list` from `at` on. Gives the place behind them. */
      const plain = (n, list, at) => {
        const entry = CODES[n];
        if (!entry) throw new SyntaxError("no instruction: " + n);
        const index = (map, isOptional) => (isOptional && !isIndex(list[at]) ? 0 : look(map, list[at++]));
        const behind = [];
        for (const kind of entry.kind.split(" ")) {
          if (kind === "label") behind.push(...unsigned(label(list[at++])));
          else if (kind === "labels") {
            const all = [];
            while (isIndex(list[at])) all.push(unsigned(label(list[at++])));
            behind.push(...vector(all.slice(0, -1)), ...all[all.length - 1]);
          } else if (kind === "func" || kind === "global") behind.push(...unsigned(index(names[kind])));
          else if (kind === "local") behind.push(...unsigned(index(scope.locals)));
          else if (kind === "table") behind.push(...unsigned(index(names.table, true)));
          else if (kind === "tables") {
            const to = index(names.table, true);
            behind.push(...unsigned(to), ...unsigned(index(names.table, true)));
          } else if (kind === "elem" || kind === "data") behind.push(...unsigned(index(names[kind])));
          else if (kind === "init") behind.push(...unsigned(index(names.data)), 0);
          else if (kind === "elements") {
            const first = list[at++];
            const second = isIndex(list[at]) ? list[at++] : undefined;
            behind.push(
              ...unsigned(look(names.elem, second ?? first)),
              ...unsigned(second === undefined ? 0 : look(names.table, first)),
            );
          } else if (kind === "indirect") {
            const table = index(names.table, true);
            const [type, next] = typeUse(list, at);
            at = next;
            behind.push(...unsigned(type.index), ...unsigned(table));
          } else if (kind === "select") {
            if (isList(list[at], "result")) {
              const all = [];
              while (isList(list[at], "result")) all.push(...list[at++].slice(1).map(typeCode));
              out.push(0x1c, ...vector(all.map(t => [t])));
              return at;
            }
          } else if (kind === "zero") behind.push(0);
          else if (kind === "zeros") behind.push(0, 0);
          else if (kind === "heap") behind.push(HEAPS[list[at++]]);
          else if (kind === "memory") {
            let offset = 0n;
            let align = accessSize(n);
            if (/^offset=/.test(list[at])) offset = integer(list[at++].slice(7), 64);
            if (/^align=/.test(list[at])) align = Number(integer(list[at++].slice(6), 32));
            behind.push(...unsigned(Math.log2(align)), ...unsigned(offset));
          } else if (kind === "constant") {
            const word = list[at++];
            const bits = Number(n.slice(1, 3));
            behind.push(
              ...(n[0] === "i"
                ? signed(BigInt.asIntN(bits, integer(word, bits)))
                : little(float(word, bits), bits / 8)),
            );
          } else if (kind === "vector") {
            const lanes = lanesOf(list[at], list.slice(at + 1));
            at += 1 + lanes.length;
            behind.push(...lanes.flatMap(lane => little(lane.bits, lane.size)));
          } else if (kind === "lane") behind.push(Number(integer(list[at++], 32)));
          else if (kind === "shuffle") for (let k = 0; k < 16; k++) behind.push(Number(integer(list[at++], 32)));
        }
        for (const byte of entry.code) out.push(byte);
        for (const byte of behind) out.push(byte);
        return at;
      };
      const folded = list => {
        const head = list[0];
        if (head === "block" || head === "loop" || head === "if") {
          const id = isId(list[1]) ? list[1] : undefined;
          const [type, next] = blockType(list, id ? 2 : 1);
          let at = next;
          if (head === "if") for (; !isList(list[at], "then"); at++) folded(list[at]);
          out.push({ block: 2, loop: 3, if: 4 }[head], ...type);
          labels.push(id);
          if (head === "if") {
            sequence(list[at++].slice(1));
            if (isList(list[at], "else")) {
              out.push(5);
              sequence(list[at].slice(1));
            }
          } else sequence(list.slice(at));
          labels.pop();
          out.push(11);
          return;
        }
        const mark = out.length;
        const at = plain(head, list, 1);
        const own = out.splice(mark);
        for (const operand of list.slice(at)) folded(operand);
        for (const byte of own) out.push(byte);
      };
      const sequence = list => {
        for (let at = 0; at < list.length;) {
          const item = list[at];
          if (Array.isArray(item)) {
            folded(item);
            at++;
          } else if (item === "block" || item === "loop" || item === "if") {
            at++;
            const id = isId(list[at]) ? list[at++] : undefined;
            const [type, next] = blockType(list, at);
            at = next;
            out.push({ block: 2, loop: 3, if: 4 }[item], ...type);
            labels.push(id);
          } else if (item === "else" || item === "end") {
            at++;
            if (isId(list[at])) at++;
            out.push(item === "else" ? 5 : 11);
            if (item === "end") labels.pop();
          } else at = plain(item, list, at + 1);
        }
      };
      sequence(items);
      return out;
    };
    const expression = items => [...code(items, { labels: [], locals: {} }), 11];
    const offsetOf = item => expression(isList(item, "offset") ? item.slice(1) : [item]);
    const elementList = (items, i) => {
      if (items[i] === "func") return { indices: items.slice(i + 1) };
      if (items[i] in TYPES)
        return {
          type: TYPES[items[i]],
          expressions: items.slice(i + 1).map(item => (isList(item, "item") ? item.slice(1) : [item])),
        };
      return { indices: items.slice(i) };
    };

    /** The exports and the import that stand inside of a definition. */
    const inline = (space, field, i, describe) => {
      const index = spaces[space].length;
      for (; isList(field[i], "export"); i++) exports.push([field[i][1].bytes, space, () => index]);
      if (!isList(field[i], "import")) return [i, false];
      const [, module, member] = field[i];
      imports.push([module.bytes, member.bytes, () => describe(i + 1)]);
      return [i + 1, true];
    };
    const KINDS = { func: 0, table: 1, memory: 2, global: 3 };

    for (const field of fields) {
      if (field[0] !== "type") continue;
      const id = isId(field[1]) ? field[1] : undefined;
      if (id) typeNames[id] = types.length;
      types.push(declared(field[id ? 2 : 1], 1)[0]);
    }
    for (const field of fields) {
      const kind = field[0];
      let i = 1;
      const id = isId(field[i]) ? field[i++] : undefined;
      if (kind === "import") {
        const [, module, member, what] = field;
        const own = isId(what[1]) ? what[1] : undefined;
        const from = own ? 2 : 1;
        add(what[0], own, { imported: true });
        imports.push([module.bytes, member.bytes, () => describeImport(what[0], what, from)]);
      } else if (kind === "func") {
        const [next, isImport] = inline("func", field, i, at => [0, ...unsigned(typeUse(field, at)[0].index)]);
        const entry = { imported: isImport };
        add("func", id, entry);
        if (!isImport)
          later.push(() => {
            const [type, after] = typeUse(field, next);
            const locals = { ...type.names };
            const own = [];
            let at = after;
            for (; isList(field[at], "local"); at++) {
              if (isId(field[at][1])) {
                if (field[at][1] in locals) throw new SyntaxError("a name twice");
                locals[field[at][1]] = type.params.length + own.length;
                own.push(typeCode(field[at][2]));
              } else own.push(...field[at].slice(1).map(typeCode));
            }
            const groups = [];
            for (const t of own) {
              if (groups.length && groups[groups.length - 1][1] === t) groups[groups.length - 1][0]++;
              else groups.push([1, t]);
            }
            entry.type = type.index;
            entry.body = [
              ...vector(groups.map(([count, t]) => [...unsigned(count), t])),
              ...code(field.slice(at), { labels: [undefined], locals }),
              11,
            ];
          });
      } else if (kind === "table") {
        const [next, isImport] = inline("table", field, i, at => describeImport("table", field, at));
        const entry = { imported: isImport };
        const index = add("table", id, entry);
        if (isImport) continue;
        if (field[next] in TYPES) {
          const type = TYPES[field[next]];
          const list = field[next + 1].slice(1);
          const items = Array.isArray(list[0])
            ? { type, expressions: list.map(item => (isList(item, "item") ? item.slice(1) : [item])) }
            : { indices: list };
          entry.type = [type, 1, ...unsigned(list.length), ...unsigned(list.length)];
          add("elem", undefined, { mode: "active", table: () => index, offset: () => [0x41, 0, 11], items });
        } else entry.type = describeImport("table", field, next).slice(1);
      } else if (kind === "memory") {
        const [next, isImport] = inline("memory", field, i, at => describeImport("memory", field, at));
        const entry = { imported: isImport };
        const index = add("memory", id, entry);
        if (isImport) continue;
        if (isList(field[next], "data")) {
          const bytes = field[next].slice(1).flatMap(text => text.bytes);
          const pages = Math.ceil(bytes.length / 65536);
          entry.type = [1, ...unsigned(pages), ...unsigned(pages)];
          add("data", undefined, { memory: () => index, offset: () => [0x41, 0, 11], bytes });
        } else entry.type = limits(field, next)[0];
      } else if (kind === "global") {
        const [next, isImport] = inline("global", field, i, at => describeImport("global", field, at));
        const entry = { imported: isImport };
        add("global", id, entry);
        if (!isImport)
          later.push(() => {
            entry.bytes = [...globalType(field[next]), ...expression(field.slice(next + 1))];
          });
      } else if (kind === "export") {
        const [, member, what] = field;
        exports.push([member.bytes, what[0], () => look(names[what[0]], what[1])]);
      } else if (kind === "start") {
        const word = id ?? field[1];
        later.push(() => (start = look(names.func, word)));
      } else if (kind === "elem") {
        const entry = { mode: "passive" };
        if (field[i] === "declare") {
          entry.mode = "declared";
          i++;
        } else if (
          Array.isArray(field[i]) ||
          (typeof field[i] === "string" && /^[0-9]/.test(field[i]) && Array.isArray(field[i + 1]))
        ) {
          let table = "0";
          if (isList(field[i], "table")) table = field[i++][1];
          else if (!Array.isArray(field[i])) table = field[i++];
          const offset = field[i++];
          entry.mode = "active";
          entry.table = () => look(names.table, table);
          entry.offset = () => offsetOf(offset);
        }
        entry.items = elementList(field, i);
        add("elem", id, entry);
      } else if (kind === "data") {
        const entry = {};
        if (field[i] !== undefined && !field[i].bytes) {
          let memory = "0";
          if (isList(field[i], "memory")) memory = field[i++][1];
          else if (!Array.isArray(field[i])) memory = field[i++];
          const offset = field[i++];
          entry.memory = () => look(names.memory, memory);
          entry.offset = () => offsetOf(offset);
        }
        entry.bytes = field.slice(i).flatMap(text => text.bytes);
        add("data", id, entry);
      } else if (kind !== "type") throw new SyntaxError("no field: " + kind);
    }
    function describeImport(space, items, at) {
      if (space === "func") return [0, ...unsigned(typeUse(items, at)[0].index)];
      if (space === "global") return [3, ...globalType(items[at])];
      const [bytes, next] = limits(items, at);
      return space === "table" ? [1, typeCode(items[next]), ...bytes] : [2, ...bytes];
    }

    const importBytes = imports.map(([module, member, describe]) => [
      ...vector(module.map(b => [b])),
      ...vector(member.map(b => [b])),
      ...describe(),
    ]);
    later.forEach(run => run());
    const defined = space => spaces[space].filter(entry => !entry.imported);
    const elements = spaces.elem.map(({ mode, table, offset, items }) => {
      const isActive = mode === "active";
      const index = isActive ? table() : 0;
      const type = items.type ?? 0x70;
      const isNamed = isActive ? index !== 0 || type !== 0x70 : true;
      const flags = (isActive ? (isNamed ? 2 : 0) : mode === "passive" ? 1 : 3) | (items.expressions ? 4 : 0);
      const list = items.expressions
        ? items.expressions.map(expression)
        : items.indices.map(word => unsigned(look(names.func, word)));
      return [
        flags,
        ...(isActive ? [...(isNamed ? unsigned(index) : []), ...offset()] : []),
        ...(isNamed ? [items.expressions ? type : 0] : []),
        ...vector(list),
      ];
    });
    const datas = spaces.data.map(({ memory, offset, bytes }) => {
      const index = offset ? memory() : 0;
      return [
        ...(offset ? (index ? [2, ...unsigned(index)] : [0]) : [1]),
        ...(offset ? offset() : []),
        ...unsigned(bytes.length),
        ...bytes,
      ];
    });
    const parts = [[0, 0x61, 0x73, 0x6d, 1, 0, 0, 0]];
    const put = (id, items) => items.length && parts.push(section(id, vector(items)));
    put(
      1,
      types.map(({ params, results }) => [0x60, ...vector(params.map(t => [t])), ...vector(results.map(t => [t]))]),
    );
    put(2, importBytes);
    put(
      3,
      defined("func").map(entry => unsigned(entry.type)),
    );
    put(
      4,
      defined("table").map(entry => entry.type),
    );
    put(
      5,
      defined("memory").map(entry => entry.type),
    );
    put(
      6,
      defined("global").map(entry => entry.bytes),
    );
    put(
      7,
      exports.map(([bytes, space, index]) => [...vector(bytes.map(b => [b])), KINDS[space], ...unsigned(index())]),
    );
    if (start !== undefined) parts.push(section(8, unsigned(start)));
    put(9, elements);
    if (datas.length) parts.push(section(12, unsigned(datas.length)));
    put(
      10,
      defined("func").map(entry => [...unsigned(entry.body.length), ...entry.body]),
    );
    put(11, datas);
    const size = parts.reduce((sum, part) => sum + part.length, 0);
    const bytes = new Uint8Array(size);
    let at = 0;
    for (const part of parts) {
      bytes.set(part, at);
      at += part.length;
    }
    return bytes;
  }

  /** What our errors say for the words of the specification. */
  const TRAPS = {
    "integer divide by zero": /^Division by zero|divide by zero|remainder by zero/,
    "integer overflow": /^Integer overflow|Out of bounds Trunc|unrepresentable/,
    "invalid conversion to integer": /Out of bounds Trunc|unrepresentable/,
    "out of bounds memory access": /memory access|data segment|segment/,
    "out of bounds table access": /table access|table index|elements? segment/,
    "undefined element": /call_indirect|table index/,
    "uninitialized element": /signature that does not match|null function|signature mismatch/,
    "indirect call type mismatch": /signature that does not match|signature mismatch|null function/,
    unreachable: /[Uu]nreachable/,
  };

  function runWast(source) {
    const result = { passed: 0, failed: [], skipped: 0 };
    const externs = {};
    const extern = n => (externs[n] ??= { extern: n });
    const registered = {
      spectest: {
        global_i32: 666,
        global_i64: 666n,
        global_f32: 666.6,
        global_f64: 666.6,
        table: new WebAssembly.Table({ initial: 10, maximum: 20, element: "anyfunc" }),
        memory: new WebAssembly.Memory({ initial: 1, maximum: 2 }),
        print() {},
        print_i32() {},
        print_i64() {},
        print_f32() {},
        print_f64() {},
        print_i32_f32() {},
        print_f64_f64() {},
      },
    };
    const named = {};
    let current;
    const textOf = ({ bytes }) => decodeURIComponent(bytes.map(b => "%" + b.toString(16).padStart(2, "0")).join(""));
    const bytesOf = module => {
      let i = typeof module[1] === "string" && module[1][0] === "$" ? 2 : 1;
      const kind = module[i];
      if (kind === "binary") return Uint8Array.from(module.slice(i + 1).flatMap(text => text.bytes));
      if (kind === "quote") {
        const quoted = read(
          module
            .slice(i + 1)
            .map(({ bytes }) => bytes.map(b => String.fromCharCode(b)).join(""))
            .join("\n"),
        );
        return assemble(Array.isArray(quoted[0]) && quoted[0][0] === "module" ? quoted[0].slice(1) : quoted);
      }
      return assemble(module.slice(i));
    };
    const instantiate = module => new WebAssembly.Instance(new WebAssembly.Module(bytesOf(module)), registered);
    const isReference = item => /^ref\./.test(item[0]);

    /** The type, and for each part of the value its bits and those of them that count. */
    const constant = item => {
      const [head, ...rest] = item;
      const part = (word, bits, isFloat) => {
        const digits = bits === 32 ? 23n : 52n;
        const quiet = isFloat ? float("nan", bits) : 0n;
        const all = (1n << BigInt(bits)) - 1n;
        if (/^nan:canonical$/.test(word)) return { bits: quiet, counts: all >> 1n, size: bits / 8 };
        if (/^nan:arithmetic$/.test(word)) return { bits: quiet, counts: quiet, size: bits / 8, digits };
        return { bits: isFloat ? float(word, bits) : integer(word, bits), counts: all, size: bits / 8 };
      };
      if (head === "v128.const") {
        const [, kind, bits, count] = /^([if])(\d+)x(\d+)$/.exec(rest[0]);
        return {
          type: "v128",
          parts: rest.slice(1, 1 + Number(count)).map(word => part(word, Number(bits), kind === "f")),
        };
      }
      return { type: head.slice(0, 3), parts: [part(rest[0], Number(head.slice(1, 3)), head[0] === "f")] };
    };
    const joined = (parts, key) => parts.flatMap(part => little(part[key], part.size));
    const code = ({ type, parts }) => {
      const bytes = joined(parts, "bits");
      if (type === "v128") return [0xfd, 12, ...bytes];
      if (type[0] === "f") return [type === "f32" ? 0x43 : 0x44, ...bytes];
      const bits = parts[0].size * 8;
      return [type === "i32" ? 0x41 : 0x42, ...signed(BigInt.asIntN(bits, parts[0].bits))];
    };
    /** A module that calls the import with these arguments. Its function gives 1 if the results are as they should be. */
    const caller = (args, results) => {
      const types = list => vector(list.map(({ type }) => [TYPES[type]]));
      const body = [...vector(results.map(({ type }) => [1, TYPES[type]])), ...args.flatMap(code), 0x10, 0];
      for (let i = results.length - 1; i >= 0; i--) body.push(0x21, ...unsigned(i));
      body.push(0x42, 0);
      const mixed = (load, part) =>
        body.push(
          ...load,
          0x42,
          ...signed(BigInt.asIntN(64, part.counts)),
          0x83,
          0x42,
          ...signed(BigInt.asIntN(64, part.bits & part.counts)),
          0x85,
          0x84,
        );
      results.forEach(({ type, parts }, i) => {
        const get = [0x20, ...unsigned(i)];
        if (type === "v128") {
          const words = key => {
            const bytes = joined(parts, key);
            return [0, 8].map(from =>
              bytes.slice(from, from + 8).reduce((sum, b, n) => sum | (BigInt(b) << BigInt(8 * n)), 0n),
            );
          };
          const bits = words("bits");
          const counts = words("counts");
          for (const lane of [0, 1]) mixed([...get, 0xfd, 29, lane], { bits: bits[lane], counts: counts[lane] });
        } else mixed([...get, ...{ i32: [0xad], i64: [], f32: [0xbc, 0xad], f64: [0xbd] }[type]], parts[0]);
      });
      body.push(0x50, 11);
      return Uint8Array.from([
        0,
        0x61,
        0x73,
        0x6d,
        1,
        0,
        0,
        0,
        ...section(
          1,
          vector([
            [0x60, ...types(args), ...types(results)],
            [0x60, 0, 1, 0x7f],
          ]),
        ),
        ...section(2, [1, 1, 97, 1, 98, 0, 0]),
        ...section(3, [1, 1]),
        ...section(7, [1, 1, 99, 0, 1]),
        ...section(10, vector([[...unsigned(body.length), ...body]])),
      ]);
    };
    const link = (args, results, member) =>
      new WebAssembly.Instance(new WebAssembly.Module(caller(args, results)), { a: { b: member } });
    const values = (args, wants) => {
      const forScript = item => {
        if (item[0] === "ref.null") return null;
        if (item[0] === "ref.extern") return extern(item[1]);
        const { type, parts } = constant(item);
        if (type === "v128") throw new TypeError("a script has no vectors");
        if (type === "i32") return Number(BigInt.asIntN(32, parts[0].bits));
        if (type === "i64") return BigInt.asIntN(64, parts[0].bits);
        const view = new DataView(new ArrayBuffer(8));
        little(parts[0].bits, parts[0].size).forEach((b, i) => view.setUint8(i, b));
        return type === "f32" ? view.getFloat32(0, true) : view.getFloat64(0, true);
      };
      const matches = (value, item) => {
        if (item[0] === "ref.func") return typeof value === "function";
        if (item[0] === "ref.extern" && item.length === 1) return value !== null;
        return Object.is(value, forScript(item));
      };
      return [
        args.map(forScript),
        got =>
          wants.length > 1
            ? wants.every((want, i) => matches(got[i], want))
            : wants.length
              ? matches(got, wants[0])
              : got === undefined,
      ];
    };
    /** Does what an action says and tells whether it gives `wants`. Without them the results do not matter; a script cannot get a vector, a module can. */
    const perform = (action, wants) => {
      const [kind, ...rest] = action;
      const exports = typeof rest[0] === "string" ? named[rest.shift()] : current;
      const member = exports[textOf(rest.shift())];
      if (kind === "get") return values([], wants)[1](member.value);
      if (!wants) {
        try {
          member(...values(rest, [])[0]);
        } catch (error) {
          if (!(error instanceof TypeError) || rest.some(isReference)) throw error;
          const vector128 = { type: "v128", parts: [0, 0].map(() => ({ bits: 0n, counts: 0n, size: 8 })) };
          link(rest.map(constant), [vector128], member).exports.c();
        }
        return true;
      }
      if (rest.concat(wants).some(isReference)) {
        const [args, matches] = values(rest, wants);
        return matches(member(...args));
      }
      return link(rest.map(constant), wants.map(constant), member).exports.c() === 1;
    };
    const brief = item => {
      const show = x =>
        Array.isArray(x)
          ? "(" + x.map(show).join(" ") + ")"
          : x.bytes
            ? JSON.stringify(x.bytes.map(b => String.fromCharCode(b)).join(""))
            : x;
      return show(item).slice(0, 160);
    };
    const claims = (command, run) => {
      let why;
      try {
        why = run();
      } catch (error) {
        why = error.name + ": " + error.message;
      }
      if (why === undefined) result.passed++;
      else result.failed.push(why.slice(0, 160) + " | " + brief(command));
    };
    const throws = (run, isRight) => {
      try {
        run();
      } catch (error) {
        return isRight(error) ? undefined : "threw " + error.name + ": " + error.message;
      }
      return "threw nothing";
    };
    const isTrap = words => error => {
      const known = Object.keys(TRAPS).find(key => words.startsWith(key));
      return error instanceof WebAssembly.RuntimeError && (!known || TRAPS[known].test(error.message));
    };

    const FIELDS = ["type", "import", "func", "table", "memory", "global", "export", "start", "elem", "data"];
    const commands = read(source);
    for (const command of FIELDS.includes(commands[0]?.[0]) ? [["module", ...commands]] : commands) {
      const [head] = command;
      if (head === "module") {
        claims(command, () => {
          current = undefined;
          const { exports } = instantiate(command);
          current = exports;
          if (typeof command[1] === "string" && command[1][0] === "$") named[command[1]] = exports;
        });
      } else if (head === "register") {
        registered[textOf(command[1])] = command[2] ? named[command[2]] : current;
      } else if (head === "invoke" || head === "get") {
        claims(command, () => {
          perform(command);
        });
      } else if (head === "assert_return") {
        claims(command, () => (perform(command[1], command.slice(2)) ? undefined : "another result"));
      } else if (head === "assert_trap") {
        const isRight = isTrap(textOf(command[2]));
        claims(command, () =>
          throws(() => (command[1][0] === "module" ? instantiate(command[1]) : perform(command[1])), isRight),
        );
      } else if (head === "assert_exhaustion") {
        claims(command, () =>
          throws(
            () => perform(command[1]),
            error => error instanceof RangeError,
          ),
        );
      } else if (head === "assert_invalid" || head === "assert_malformed") {
        if (head === "assert_malformed" && command[1].includes("quote")) {
          result.skipped++;
          continue;
        }
        claims(command, () => {
          let bytes;
          try {
            bytes = bytesOf(command[1]);
          } catch (error) {
            return "cannot be assembled: " + error.message;
          }
          return throws(
            () => new WebAssembly.Module(bytes),
            error => error instanceof WebAssembly.CompileError,
          );
        });
      } else if (head === "assert_unlinkable") {
        claims(command, () =>
          throws(
            () => instantiate(command[1]),
            error =>
              error instanceof WebAssembly.LinkError ||
              (error instanceof TypeError && /unknown import/.test(textOf(command[2]))),
          ),
        );
      } else result.failed.push("no command: " + head);
    }
    return result;
  }
  return { runWast, assemble };
})();

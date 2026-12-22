// The `@begin name … @end` tables of a C++ file, as the structs of JavaScriptCore's runtime/Lookup.h.
// A row is `key value Attribute|Attribute`; that of a function goes on with `length [intrinsic]`.
import { readFileSync } from "node:fs";
import { assert, BuildError } from "../../scripts/build/error.ts";
import { fail, readOptions, writeOutputs } from "./generator.ts";

const [secret0, secret1, secret2] = [0x2d358dccaa6c78a5n, 0x8bb84b93962eacc9n, 0x4b33a62ed433d4a3n];

function mix(a: bigint, b: bigint): bigint {
  const product = a * b;
  return BigInt.asUintN(64, product) ^ (product >> 64n);
}

/** `Bun.hash.rapidhash`, which node does not have. */
function rapidhash(bytes: Buffer): bigint {
  const { length } = bytes;
  const u8 = (at: number) => BigInt(bytes.readUInt8(at));
  const u32 = (at: number) => BigInt(bytes.readUInt32LE(at));
  const u64 = (at: number) => bytes.readBigUInt64LE(at);

  let state = mix(secret0, secret1) ^ BigInt(length);
  let a = 0n;
  let b = 0n;
  if (length > 16) {
    let at = 0;
    if (length > 48) {
      let [x, y, z] = [state, state, state];
      for (; length - at >= 48; at += 48) {
        x = mix(u64(at) ^ secret0, u64(at + 8) ^ x);
        y = mix(u64(at + 16) ^ secret1, u64(at + 24) ^ y);
        z = mix(u64(at + 32) ^ secret2, u64(at + 40) ^ z);
      }
      state = x ^ y ^ z;
    }
    if (length - at > 16) state = mix(u64(at) ^ secret2, u64(at + 8) ^ state ^ secret1);
    if (length - at > 32) state = mix(u64(at + 16) ^ secret2, u64(at + 24) ^ state);
    a = u64(length - 16);
    b = u64(length - 8);
  } else if (length >= 4) {
    const step = (length & 24) >> (length >> 3);
    a = (u32(0) << 32n) | u32(length - 4);
    b = (u32(step) << 32n) | u32(length - 4 - step);
  } else if (length > 0) {
    a = (u8(0) << 56n) | (u8(length >> 1) << 32n) | u8(length - 1);
  }
  const product = (a ^ secret1) * (b ^ state);
  return mix(BigInt.asUintN(64, product) ^ secret0 ^ BigInt(length), (product >> 64n) ^ secret1);
}

/** The hash that the engine has for the same string (wtf/text/RapidHash.h), where 0 is no hash. */
export function hashOf(key: string): number {
  return Number(BigInt.asUintN(24, rapidhash(Buffer.from(key)))) || 0x800000;
}

interface Row {
  key: string;
  /** With `--engine=quickjs`: the initializer of an `LkLazyProperty` of src/quickjs/realm.h, and what it needs before the table. */
  lazy?: { initializer: string; definition?: string };
  attributes: string;
  intrinsic: string;
  /** The arguments of a constructor of `HashTableValue::ValueStorage`. */
  storage: string[];
}

function splitRow(table: string, line: string) {
  const unreadable = `${table}: cannot read \`${line}\``;
  const [, key, value, list, length, intrinsic = "NoIntrinsic"] =
    /^([\w$][\w$./-]*)\s+(\S+)\s+(\w+(?:\|\w+)*)(?:\s+(0|[1-9]\d*)(?:\s+(\w+))?)?$/.exec(line) ?? [];
  assert(key && value && list, unreadable);
  return { key, value, names: list.split("|"), length, intrinsic, unreadable };
}

/**
 * The C name of a function, as bindgen-emit-c.ts has it: `Bun::Bindgen::Generated::Blob::jsSlice` is `bindgen_Blob_jsSlice`.
 * The getter of a constructor, `get<Name>Constructor`, has no namespace.
 */
function cNameOf(name: string): string {
  const [, namespace, member] = /^&?Bun::Bindgen::Generated::(\w+)::(\w+)$/.exec(name) ?? [];
  if (!namespace) return name.replace(/^&?(?:\w+::)*/, "");
  return /^get\w+Constructor$/.test(member!) ? member! : `bindgen_${namespace}_${member}`;
}

/** thing -> setThing, jsThing -> setJSThing */
function setterOf(table: string, getter: string): string {
  const setter = getter.replace(/\b(js(?=[A-Z])|\w)(?=\w*$)/, start => `set${start.toUpperCase()}`);
  assert(setter !== getter, `${table}: ${getter} gives no name for a setter`);
  return setter;
}

/** The same row as a property that unit `vm` makes at the first read (`lk_lazy_define`). */
function readLazyRow(table: string, line: string): Row {
  const { key, value, names, length, unreadable } = splitRow(table, line);
  const has = (name: string) => names.includes(name);
  const flags = [
    ...(has("DontDelete") ? [] : ["JS_PROP_CONFIGURABLE"]),
    ...(has("ReadOnly") ? [] : ["JS_PROP_WRITABLE"]),
    ...(has("DontEnum") ? [] : ["JS_PROP_ENUMERABLE"]),
  ];
  const row = (kind: string, member: string, definition?: string): Row => ({
    key,
    attributes: "",
    intrinsic: "",
    storage: [],
    lazy: {
      initializer: `{ "${key}", LK_LAZY_${kind}, ${flags.join(" | ") || "0"}, ${length ?? 0}, ${member} }`,
      definition,
    },
  });
  assert(!has("Constructable"), `${table}: ${key} is a constructor, which no lazy property makes`);
  if (value === "JSBuiltin") return row("BUILTIN_FUNCTION", `.text = "${key}"`);
  if (has("Function")) {
    assert(length, `${table}: the function ${key} has no length`);
    return row("FUNCTION", `.function = ${cNameOf(value)}`);
  }
  assert(!length, unreadable);
  if (has("ConstantInteger")) {
    const name = `${table}_${key}`;
    assert(/^\w+$/.test(name), `${table}: ${key} is not a name in C`);
    return row(
      "VALUE",
      `.value = ${name}`,
      `static LkValue ${name}(JSContext *ctx)\n{\n    return lk_peek(JS_NewInt64(ctx, ${value}));\n}\n`,
    );
  }
  if (has("PropertyCallback")) return row("VALUE", `.value = ${cNameOf(value)}`);
  if (has("CustomAccessor")) {
    const getter = cNameOf(value);
    const setter = has("ReadOnly") ? "NULL" : setterOf(table, getter);
    return row("ACCESSOR", `.accessor = { ${getter}, ${setter} }`);
  }
  throw new BuildError(`${table}: ${key} is what only a GlobalObject in C++ has`);
}

function readRow(table: string, line: string): Row {
  const { key, value, names, length, intrinsic, unreadable } = splitRow(table, line);
  const has = (name: string) => names.includes(name);
  const isBuiltin = value === "JSBuiltin";
  assert(
    !["Accessor", "DOMJITAttribute", "DOMJITFunction"].some(has) && (isBuiltin || !has("Builtin")),
    `${table}: the engine takes ${key} for a kind of value that is not generated`,
  );
  const attributes = `static_cast<unsigned>(${names.map(name => `PropertyAttribute::${name}`).join("|")})`;
  const row = (...storage: string[]): Row => ({ key, attributes, intrinsic, storage });
  const offset = () => {
    const [, owner, member] = /^(.+)::(\w+)$/.exec(value) ?? [];
    assert(owner && member, `${table}: ${value} is not Class::member`);
    return `OBJECT_OFFSETOF(${owner}, ${member})`;
  };

  if (isBuiltin || has("Function")) {
    assert(length, `${table}: the function ${key} has no length`);
    if (!isBuiltin) return row("NativeFunctionType", value.replace(/^&?/, "&"), length);
    const generator = `${table.replace(/Table$/, "")}${key.charAt(0).toUpperCase()}${key.slice(1)}CodeGenerator`;
    return {
      ...row("BuiltinGeneratorType", generator, length),
      attributes: `((${attributes}) & ~PropertyAttribute::Function) | PropertyAttribute::Builtin`,
    };
  }
  assert(!length, unreadable);
  if (has("ConstantInteger")) return row("ConstantType", value);
  if (has("CellProperty")) return row("LazyCellPropertyType", offset());
  if (has("ClassStructure")) return row("LazyClassStructureType", offset());
  if (has("PropertyCallback")) return row("LazyPropertyType", value);
  if (has("ReadOnly")) return row("GetterSetterType", value, "0");
  return row("GetterSetterType", value, setterOf(table, value));
}

function readRows(table: string, lines: string[], os: string, readRow: (table: string, line: string) => Row): Row[] {
  const rows = new Map<string, Row>();
  let open: "#if" | "#else" | undefined;
  let holds = true;
  for (const line of lines) {
    const condition = /^#if\s+(!?)OS\((WINDOWS|DARWIN|LINUX)\)$/.exec(line);
    if (condition && !open) {
      open = "#if";
      holds = condition[1] ? condition[2] !== os : condition[2] === os;
    } else if (line === "#else" && open === "#if") {
      open = "#else";
      holds = !holds;
    } else if (line === "#endif" && open) {
      open = undefined;
      holds = true;
    } else if (line) {
      const row = readRow(table, line);
      if (!holds) continue;
      assert(!rows.has(row.key), `${table}: ${row.key} is there twice`);
      rows.set(row.key, row);
    }
  }
  assert(!open, `${table}: #if without #endif`);
  return [...rows.values()];
}

/** The `index` and the `indexMask` of a `HashTable`. */
export function indexOfTable(keys: readonly string[]) {
  let buckets = 1;
  while (buckets < keys.length * 2) buckets *= 2;
  const index = Array.from({ length: buckets }, () => ({ value: -1, next: -1 }));
  keys.forEach((key, value) => {
    let entry = index[hashOf(key) & (buckets - 1)]!;
    while (entry.next !== -1) entry = index[entry.next]!;
    if (entry.value === -1) entry.value = value;
    else entry.next = index.push({ value, next: -1 }) - 1;
  });
  return { index, mask: buckets - 1 };
}

function printTable(table: string, rows: Row[]): string {
  const { index, mask } = indexOfTable(rows.map(row => row.key));
  // `seenPropertyAttributes` is a mask in the engine. `true` is 1 there, which is the bit of no attribute.
  const seen = rows.some(row => row.storage[0] === "GetterSetterType");
  return [
    `static constinit const struct CompactHashIndex ${table}Index[${index.length}] = {`,
    ...index.map(({ value, next }) => `    { ${value}, ${next} },`),
    "};",
    "",
    `static constinit const struct HashTableValue ${table}Values[${rows.length}] = {`,
    ...rows.map(
      ({ key, attributes, intrinsic, storage }) =>
        `   { "${key}"_s, ${attributes}, ${intrinsic}, { HashTableValue::${storage.join(", ")} } },`,
    ),
    "};",
    "",
    `static constinit const struct HashTable ${table} =`,
    `    { ${rows.length}, ${mask}, ${seen}, nullptr, ${table}Values, ${table}Index };`,
    "",
  ].join("\n");
}

function printLazyTable(table: string, rows: Row[]): string {
  return [
    ...rows.flatMap(({ lazy }) => lazy?.definition ?? []),
    `static const LkLazyProperty ${table}[${rows.length}] = {`,
    ...rows.map(({ lazy }) => `    ${lazy!.initializer},`),
    "};",
    "",
  ].join("\n");
}

const osOfPlatform = new Map([
  ["win32", "WINDOWS"],
  ["darwin", "DARWIN"],
  ["linux", "LINUX"],
  ["android", "LINUX"],
  ["freebsd", "FREEBSD"],
]);

export function createHashTables(source: string, platform: string, engine: "jsc" | "quickjs" = "jsc"): string {
  const os = osOfPlatform.get(platform);
  assert(os, `${platform} is not one of ${[...osOfPlatform.keys()].join(", ")}`);
  const shape = "a table is `@begin name`, rows and `@end`, each on a line of its own";
  const [, ...tables] = source.split(/^[ \t]*@begin\b/m);
  assert(tables.length > 0, shape);
  const printed = tables.map(text => {
    const [table, ...lines] = text.split("\n").map(line => line.trim());
    const end = lines.indexOf("@end");
    assert(table && /^\w+$/.test(table) && end !== -1, shape);
    const rows = lines.slice(0, end);
    return engine === "jsc"
      ? printTable(table, readRows(table, rows, os, readRow))
      : printLazyTable(table, readRows(table, rows, os, readLazyRow));
  });
  return `#pragma once\n// File generated via \`create-hash-table.ts\`\n${printed.join("\n")}`;
}

if (import.meta.main) {
  const { input, output, platform, engine } = readOptions({
    input: "path",
    output: "path",
    platform: "text",
    /** `jsc`, which is the default, or `quickjs`. */
    engine: "text?",
  });
  let header: string;
  try {
    assert(engine === undefined || engine === "jsc" || engine === "quickjs", `${engine} is neither jsc nor quickjs`);
    header = createHashTables(readFileSync(input, "utf8"), platform, engine);
  } catch (error) {
    if (!(error instanceof BuildError)) throw error;
    fail(new BuildError(error.message, { file: input }));
  }
  writeOutputs(new Map([[output, header]]));
}

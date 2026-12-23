/**
 * Makes `t2_list.h` and `t2_stencils.h` out of `t2_ops.h`: the numbered list of the operations, and the machine code of each one, which clang
 * compiles with an unknown address for every operand. Both files are checked in, a build of Lokma does not run this.
 *
 *     . "$LOKMA/tools/env.sh" && bun src/quickjs/jit/stencils.ts [--check]
 *
 * `--check` changes nothing and fails if the files are not what this would write. It needs clang 23, as another compiler makes other code.
 */
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";

const COMPILER = 23;
const here = import.meta.dirname;
const at = (name: string) => join(here, name);
const checks = process.argv.includes("--check");

/** What each macro of `t2_ops.h` that defines several operations makes of its first argument. */
const FAMILIES: Record<string, (name: string) => string[]> = {
  ARITHMETIC: name => [`${name}_ss`, `${name}_si`],
  INTEGERS: name => [`${name}_ss`, `${name}_si`],
  COMPARE: name => [`j${name}_ss`, `jn${name}_ss`, `j${name}_si`, `jn${name}_si`, `${name}_ss`],
  TEST: name => [`j${name}`, `jn${name}`, `is_${name}`, `isnt_${name}`],
};

function operations(): string[] {
  const names: string[] = [];
  for (const line of readFileSync(at("t2_ops.h"), "utf8").split("\n")) {
    const single = /^T2_OP\((\w+)\)/.exec(line);
    const family = /^T2_(ARITHMETIC|INTEGERS|COMPARE|TEST)\((\w+), /.exec(line);
    if (single) names.push(single[1]);
    else if (family) names.push(...FAMILIES[family[1]](family[2]));
  }
  if (new Set(names).size !== names.length) throw new Error("two operations have the same name");
  return names;
}

function listOf(names: string[]): string {
  const rows = names.map(name => `    X(${name})`).join(" \\\n");
  return `/// Written by stencils.ts from t2_ops.h.\n#define T2_LIST(X) \\\n${rows}\n`;
}

/** The expressions of `T2_LAYOUT`, in the order of the table. */
function layoutExpressions(): string[] {
  const text = readFileSync(at("t2_layout.h"), "utf8");
  const found: string[] = [];
  const body = text.slice(text.indexOf("T2_LAYOUT(X)") + "T2_LAYOUT(X)".length);
  for (let i = body.indexOf("X("); i >= 0; i = body.indexOf("X(", i)) {
    const start = i + 2;
    let depth = 1;
    for (i = start; depth; i++) depth += body[i] === "(" ? 1 : body[i] === ")" ? -1 : 0;
    found.push(body.slice(start, i - 1));
  }
  return found;
}

const FLAGS = [
  "-std=gnu17",
  "-O3",
  "-march=nehalem",
  "-D_GNU_SOURCE",
  "-DLOKMA_JIT",
  "-DT2_MAKE_STENCILS",
  "-funsigned-char",
  "-w",
  "-fno-pic",
  "-fno-exceptions",
  "-fno-stack-protector",
  "-fno-unwind-tables",
  "-fno-asynchronous-unwind-tables",
  "-ffunction-sections",
  "-fdata-sections",
  "-fomit-frame-pointer",
  "-momit-leaf-frame-pointer",
  "-fno-jump-tables",
  "-fno-addrsig",
  "-mno-implicit-float",
];

async function compile(list: string): Promise<Buffer> {
  const version = Bun.spawnSync(["clang", "--version"]).stdout.toString();
  const major = Number(/version (\d+)\./.exec(version)?.[1]);
  if (major !== COMPILER) throw new Error(`clang ${COMPILER} is needed, this is ${version.split("\n")[0] || "no clang"}`);
  const folder = mkdtempSync(join(tmpdir(), "stencils-"));
  try {
    writeFileSync(join(folder, "t2_list.h"), list);
    const object = join(folder, "stencils.o");
    const limited = Bun.which("limited");
    const engine = resolve(here, "../engine/quickjs.c");
    const command = ["clang", ...FLAGS, `-DT2_LIST_FILE="${join(folder, "t2_list.h")}"`, "-c", engine, "-o", object];
    const program = Bun.spawn(limited ? [limited, "free", ...command] : command, { stdout: "inherit", stderr: "inherit" });
    if ((await program.exited) !== 0) throw new Error("the operations do not compile");
    return readFileSync(object);
  } finally {
    rmSync(folder, { recursive: true });
  }
}

interface Section {
  name: string;
  type: number;
  offset: number;
  size: number;
  link: number;
  info: number;
}

interface ObjectSymbol {
  name: string;
  isSection: boolean;
  section: number;
  value: number;
}

/** `what` is one of `T2_IS_A` and the names after it in `t2_native.h`, or 16 and more for an address of the runtime. */
interface Hole {
  at: number;
  what: number;
  isRelative: boolean;
  addend: number;
}

const HOLES = ["A", "B", "D", "X", "P", "NEXT", "JUMP", "CALL"].map(name => `T2_HOLE_${name}`);
const IS_NEXT = 5;
const IS_CONSTANT = 8;
const FIRST_ADDRESS = 16;
const SHT_SYMTAB = 2;
const SHT_RELA = 4;
const SHT_SYMTAB_SHNDX = 18;
const STT_SECTION = 3;
const R_X86_64_64 = 1;
const RELATIVE = [2, 4];
const ABSOLUTE = [10, 11];
const JMP = 0xe9;

/** The parts of a 64-bit ELF object file that stencils need. */
class ObjectFile {
  sections: Section[] = [];
  symbols: ObjectSymbol[] = [];

  constructor(readonly data: Buffer) {
    const headers = this.u64(0x28);
    const count = data.readUInt16LE(0x3c);
    const names = data.readUInt16LE(0x3e);
    if (count === 0 || names === 0xffff) throw new Error("the object has too many sections");
    const nameAt: number[] = [];
    for (let i = 0; i < count; i++) {
      const o = headers + 64 * i;
      nameAt.push(data.readUInt32LE(o));
      this.sections.push({
        name: "",
        type: data.readUInt32LE(o + 4),
        offset: this.u64(o + 24),
        size: this.u64(o + 32),
        link: data.readUInt32LE(o + 40),
        info: data.readUInt32LE(o + 44),
      });
    }
    this.sections.forEach((section, i) => (section.name = this.text(this.sections[names], nameAt[i])));
    const table = this.sections.find(section => section.type === SHT_SYMTAB);
    if (!table) throw new Error("the object has no symbols");
    const more = this.sections.find(section => section.type === SHT_SYMTAB_SHNDX);
    for (let i = 0; i < table.size / 24; i++) {
      const o = table.offset + 24 * i;
      const index = data.readUInt16LE(o + 6);
      this.symbols.push({
        name: this.text(this.sections[table.link], data.readUInt32LE(o)),
        isSection: (data[o + 4] & 15) === STT_SECTION,
        section: index === 0xffff && more ? data.readUInt32LE(more.offset + 4 * i) : index,
        value: this.u64(o + 8),
      });
    }
  }

  u64(offset: number): number {
    return Number(this.data.readBigUInt64LE(offset));
  }

  text(table: Section, offset: number): string {
    const start = table.offset + offset;
    return this.data.toString("latin1", start, this.data.indexOf(0, start));
  }

  bytes(section: Section): Buffer {
    return this.data.subarray(section.offset, section.offset + section.size);
  }

  named(name: string): Section {
    const section = this.sections.find(section => section.name === name);
    if (!section) throw new Error(`no section ${name}`);
    return section;
  }

  relocations(section: Section) {
    const index = this.sections.indexOf(section);
    const table = this.sections.find(other => other.type === SHT_RELA && other.info === index);
    return Array.from({ length: (table?.size ?? 0) / 24 }, (_, i) => {
      const o = table!.offset + 24 * i;
      return {
        at: this.u64(o),
        kind: this.data.readUInt32LE(o + 8),
        symbol: this.symbols[this.data.readUInt32LE(o + 12)],
        addend: Number(this.data.readBigInt64LE(o + 16)),
      };
    });
  }
}

/** Collects the stencils of all operations. Equal ones, and equal constants, are there once. */
class Stencils {
  code: number[] = [];
  holes: Hole[] = [];
  addresses: string[] = [];
  constants: number[] = [];
  readonly #constantAt = new Map<string, number>();
  readonly #seen = new Map<string, { start: number; firstHole: number }>();

  constructor(readonly object: ObjectFile) {}

  #address(name: string): number {
    if (!this.addresses.includes(name)) this.addresses.push(name);
    return FIRST_ADDRESS + this.addresses.indexOf(name);
  }

  #constant(index: number, start: number, size: number): number {
    const key = `${index}:${start}`;
    let offset = this.#constantAt.get(key);
    if (offset === undefined) {
      while (this.constants.length % 16) this.constants.push(0);
      offset = this.constants.length;
      this.#constantAt.set(key, offset);
      this.constants.push(...this.object.bytes(this.object.sections[index]).subarray(start, start + size));
    }
    return offset;
  }

  #hole(operation: string, { at, kind, symbol, addend }: ReturnType<ObjectFile["relocations"]>[number]): Hole {
    const target = symbol.name.replace(/^T2_FAR_/, "");
    const isRelative = RELATIVE.includes(kind);
    if (kind === R_X86_64_64) throw new Error(`${operation}: a hole of 8 bytes for ${target}`);
    if (!isRelative && !ABSOLUTE.includes(kind)) throw new Error(`${operation}: relocation ${kind}`);
    if (HOLES.includes(target)) return { at, what: HOLES.indexOf(target), isRelative, addend };
    if (!symbol.isSection && !target.startsWith(".L")) return { at, what: this.#address(target), isRelative, addend };
    const { name } = this.object.sections[symbol.section];
    if (name.startsWith(".text.") && (isRelative || !symbol.isSection)) {
      const what = this.#address(name.slice(".text.".length).replace(/^(unlikely|hot)\./, ""));
      return { at, what, isRelative, addend: addend + symbol.value };
    }
    if (name.startsWith(".rodata.cst")) {
      const size = Number(name.slice(".rodata.cst".length));
      const behind = isRelative ? 4 : 0;
      const start = symbol.value + addend + behind;
      const offset = this.#constant(symbol.section, start - (start % size), size);
      return { at, what: IS_CONSTANT, isRelative, addend: offset + (start % size) - behind };
    }
    throw new Error(`${operation}: refers to ${name}`);
  }

  /** The row of `t2_stencils` for the operation in this section. A jump to the next operation at the very end is left out. */
  add(operation: string, section: string): string {
    const from = this.object.named(section);
    let code = this.object.bytes(from);
    const holes = this.object.relocations(from).map(relocation => this.#hole(operation, relocation));
    holes.sort((a, b) => a.at - b.at);
    const last = holes.at(-1);
    if (last?.what === IS_NEXT && last.at === code.length - 4 && code.at(-5) === JMP) {
      code = code.subarray(0, -5);
      holes.pop();
    }
    const key = `${code.toString("hex")} ${JSON.stringify(holes)}`;
    let place = this.#seen.get(key);
    if (!place) {
      place = { start: this.code.length, firstHole: this.holes.length };
      this.#seen.set(key, place);
      this.code.push(...code);
      this.holes.push(...holes);
    }
    return `{ ${place.start}, ${place.firstHole}, ${code.length}, ${holes.length} }`;
  }
}

function inRows<T>(items: T[], width: number, print: (item: T) => string, between = ""): string {
  const rows: string[] = [];
  for (let i = 0; i < items.length; i += width) rows.push("    " + items.slice(i, i + width).map(print).join(between));
  return rows.join("\n");
}

function stencilsOf(object: ObjectFile, names: string[]): string {
  const stencils = new Stencils(object);
  const tables = [".t2.", ".t2own."].map(prefix =>
    names.map(name => `        [T2O_${name}] = ${stencils.add(name, prefix + name)},`).join("\n"),
  );
  const layout = object.bytes(object.named(".t2layout"));
  const expressions = layoutExpressions();
  if (layout.length !== 4 * expressions.length) throw new Error("t2_layout.h was not read right");
  const { code, holes, addresses, constants } = stencils;
  const heading = "/// Written by stencils.ts. The machine code of the operations in t2_ops.h, x86-64, with the places that are filled in.";
  return `${heading}
#define T2_SAME(expression, value) _Static_assert((expression) == (value), "the engine has changed: run src/quickjs/jit/stencils.ts")
${expressions.map((expression, i) => `T2_SAME(${expression}, ${layout.readInt32LE(4 * i)});`).join("\n")}
static const uint8_t t2_stencil_code[${code.length}] = {
${inRows(code, 32, byte => `${byte},`)}
};
/// Offset in the operation, what goes there (below 16: an operand, above: an address of the runtime), relative or not, what is added.
static const T2Hole t2_stencil_holes[${holes.length}] = {
${inRows(holes, 6, hole => `{ ${hole.at}, ${hole.what}, ${Number(hole.isRelative)}, ${hole.addend} },`, " ")}
};
static const _Alignas(16) uint8_t t2_stencil_constants[${Math.max(1, constants.length)}] = { ${constants.join(", ") || 0} };
static const void *const t2_stencil_addresses[] = {
${addresses.map(name => `    (const void *)${name},`).join("\n")}
};
static const T2Stencil t2_stencils[2][T2O_COUNT] = {
${tables.map(rows => `    {\n${rows}\n    },`).join("\n")}
};
`;
}

const names = operations();
const list = listOf(names);
const files = { "t2_list.h": list, "t2_stencils.h": stencilsOf(new ObjectFile(await compile(list)), names) };
let stale = false;
for (const [name, text] of Object.entries(files)) {
  const isSame = (await Bun.file(at(name)).exists()) && readFileSync(at(name), "utf8") === text;
  if (isSame) continue;
  stale = true;
  if (checks) console.error(`${name} is not what the operations give: run src/quickjs/jit/stencils.ts without --check`);
  else {
    writeFileSync(at(name), text);
    console.log(`${name} written`);
  }
}
if (!stale) console.log(`${names.length} operations, ${Object.keys(files).join(" and ")} are up to date`);
process.exitCode = checks && stale ? 1 : 0;

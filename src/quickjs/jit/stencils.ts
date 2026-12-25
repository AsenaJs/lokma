/**
 * Makes `t2_list.h` and the files `t2_stencils_*.h` out of `t2_ops.h`: the numbered list of the operations, and for each target the machine
 * code of each operation, which clang compiles with an unknown address for every operand. All of them are checked in, a build of Lokma does
 * not run this.
 *
 *     . "$LOKMA/tools/env.sh" && bun src/quickjs/jit/stencils.ts [--check] [target ...]
 *
 * `--check` changes nothing and fails if the files are not what this would write. It needs clang 23 and `opt` of the same LLVM, as another
 * compiler makes other code. The C headers of the other systems come from Zig, of which nothing else is used.
 */
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { arm64, type Hole, type Processor, x64 } from "./stencils/processors.ts";
import { CoffFile, ElfFile, MachFile, type ObjectFile, type Relocation } from "./stencils/objects.ts";

const COMPILER = 23;
const here = import.meta.dirname;
const at = (name: string) => join(here, name);

interface Target {
  processor: Processor;
  read: (data: Buffer) => ObjectFile;
  flags: string[];
  /** Folders of `libc/include` in Zig, for a system that is not this one. */
  headers?: string[];
  /** Changes the assembly of the operations before it becomes an object. */
  adapt?: (assembly: string) => { assembly: string; frame?: number };
}

const TARGETS: Record<string, Target> = {
  linux_x64: {
    processor: x64,
    read: data => new ElfFile(data),
    flags: ["--target=x86_64-linux-gnu", "-march=nehalem", "-fpie"],
  },
  linux_arm64: {
    processor: arm64,
    read: data => new ElfFile(data),
    flags: ["--target=aarch64-linux-gnu", "-fpie"],
    headers: ["aarch64-linux-gnu", "generic-glibc", "aarch64-linux-any", "any-linux-any"],
    adapt: withoutBasePointer,
  },
  macos_arm64: {
    processor: arm64,
    read: data => new MachFile(data),
    flags: ["--target=arm64-apple-macos13"],
    headers: ["any-darwin-any"],
    adapt: withoutBasePointer,
  },
  windows_x64: {
    processor: x64,
    read: data => new CoffFile(data),
    flags: ["--target=x86_64-w64-windows-gnu", "-march=nehalem", "-D_WIN32_WINNT=0x0601", "-DWIN32_LEAN_AND_MEAN"],
    headers: ["any-windows-any"],
    adapt: withOneFrame,
  },
};

const FLAGS = [
  "-O3",
  "-w",
  "-ffunction-sections",
  "-fdata-sections",
  "-fno-addrsig",
  "-fno-jump-tables",
  "-fno-exceptions",
  "-fno-unwind-tables",
  "-fno-asynchronous-unwind-tables",
];

const FLAGS_OF_C = [
  "-std=gnu17",
  "-D_GNU_SOURCE",
  "-DLOKMA_JIT",
  "-DT2_MAKE_STENCILS",
  "-funsigned-char",
  "-fno-stack-protector",
  "-fomit-frame-pointer",
  "-momit-leaf-frame-pointer",
  "-mno-implicit-float",
];

/** What each macro of `t2_ops.h` that defines several operations makes of its first argument. */
const FAMILIES: Record<string, (name: string) => string[]> = {
  ARITHMETIC: name => [`${name}_ss`, `${name}_si`],
  INTEGERS: name => [`${name}_ss`, `${name}_si`],
  COMPARE: name => [`j${name}_ss`, `jn${name}_ss`, `j${name}_si`, `jn${name}_si`, `${name}_ss`],
  QUESTION: name => [name, `j${name}`, `jn${name}`],
  TEST: name => [`j${name}`, `jn${name}`, `is_${name}`, `isnt_${name}`],
};

function operations(): string[] {
  const names: string[] = [];
  for (const line of readFileSync(at("t2_ops.h"), "utf8").split("\n")) {
    const single = /^T2_OP\((\w+)\)/.exec(line);
    const family = /^T2_(ARITHMETIC|INTEGERS|COMPARE|QUESTION|TEST)\((\w+), /.exec(line);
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

/** Ends before anything is written. The last line says it, so that nobody takes the old machine code for the new one. */
function stop(reason: string): never {
  console.error(`stencils.ts: ${reason}.\nstencils.ts: nothing was written, the machine code is still the old one`);
  process.exit(1);
}

function majorOf(tool: string): number {
  if (!Bun.which(tool)) return NaN;
  return Number(/version (\d+)\./.exec(Bun.spawnSync([tool, "--version"]).stdout.toString())?.[1]);
}

function foldersOfHeaders({ headers }: Target): string[] {
  if (!headers) return [];
  const zig = Bun.which("zig");
  if (!zig) stop("the C headers of other systems come from Zig, and there is no zig in PATH");
  const { exitCode, stdout, stderr } = Bun.spawnSync([zig, "env"]);
  const library = /lib_dir"?\s*[=:]\s*"([^"]+)"/.exec(stdout.toString())?.[1];
  if (exitCode || !library) {
    const said = stderr.toString().trim().split("\n")[0] || `exit code ${exitCode}, and no lib_dir`;
    stop(`"zig env" has to say where the C headers of other systems are, and it says: ${said}. If it cannot write its cache, set ZIG_GLOBAL_CACHE_DIR to a folder that it can write`);
  }
  const folders = headers.map(name => join(library, "libc/include", name));
  for (const folder of folders) if (!existsSync(folder)) stop(`this Zig has no C headers in ${folder}`);
  return ["-nostdlibinc", ...folders.flatMap(folder => ["-isystem", folder])];
}

async function run(command: string[]) {
  const limited = Bun.which("limited");
  const program = Bun.spawn(limited ? [limited, "free", ...command] : command, { stdout: "inherit", stderr: "inherit" });
  if ((await program.exited) !== 0) throw new Error(`${command[0]} failed: the operations do not compile`);
}

const NUMBERS = /^(@T2_HOLE_[ABDX] = external )(?:dso_local )?(global .*)$/gm;
const PLACE = /^(@T2_HOLE_P = external )(?:dso_local )?(global .*)$/gm;
const FUNCTIONS = /^declare (?:dso_local )?(.*@T2_(?:HOLE|FAR)_)/gm;

/**
 * Tells LLVM what C cannot say: the operands are numbers of 32 bits, so they may stand in an instruction even in code that can lie anywhere,
 * and everything else is close by, so a distance is enough for it.
 */
function withHoles(program: string): string {
  const id = 1 + Math.max(...Array.from(program.matchAll(/^!(\d+) = /gm), found => Number(found[1])));
  return (
    program
      .replace(NUMBERS, `$1dso_local $2, !absolute_symbol !${id}`)
      .replace(PLACE, "$1dso_local $2")
      .replace(FUNCTIONS, "declare dso_local $1") + `\n!${id} = !{i64 0, i64 4294967296}\n`
  );
}

interface Compiled {
  object: ObjectFile;
  frame?: number;
}

/** Gives all operations the largest frame of them. What an operation keeps in its frame lies at the lower end, so it stays where it is. */
function withOneFrame(assembly: string): { assembly: string; frame: number } {
  const moves = Array.from(assembly.matchAll(/^\t(\w+)\t(.*, )?%rsp$/gm));
  const sizes = Array.from(assembly.matchAll(/^\tsubq\t\$(\d+), %rsp$/gm), found => Number(found[1]));
  const isPlain = moves.every(([line]) => /^\t(subq|addq)\t\$\d+, %rsp$/.test(line));
  if (!isPlain || /^\t(push|pop)/m.test(assembly)) throw new Error("an operation moves the stack pointer in another way");
  const frame = Math.max(...sizes);
  return { assembly: assembly.replace(/^(\t(?:subq|addq)\t\$)\d+(, %rsp)$/gm, `$1${frame}$2`), frame };
}

/**
 * On arm64 a function with a frame of variable size, as the interpreter is one, finds its variables with x19. Clang takes for granted that a
 * call leaves x19 alone, and gives it to a function with `preserve_none` as a register like any other. So the operations get x28 in its
 * place, which none of them has a use for. x18 belongs to the system, x29 is the frame of the caller.
 */
function withoutBasePointer(assembly: string): { assembly: string } {
  const others = assembly.replace(/^\t(?:stp|ldp)\tx29, x30, .*$|^\t(?:mov\tx29, sp|add\tx29, sp, #\d+)\b.*$/gm, "");
  const taken = /\b[xw](?:18|28|29)\b/.exec(others);
  if (taken) throw new Error(`an operation uses ${taken[0]}`);
  return { assembly: assembly.replace(/\b([xw])19\b/g, (_, size) => `${size}28`) };
}

/**
 * A move of 16 bytes between memory and a register. A processor cannot hand on what two writes of 8 bytes have left to one read of 16, nor cheaply the
 * other way round, and an operation often reads what the one before it has just written.
 */
const WHOLE = /^\t(?:v?mov(?:[au]p[sd]|dq[au])\t.*\(|v?p(?!ush|op|refetch)[a-z]+\t.*\(|(?:ldu?r|stu?r|ldn?p|stn?p)\tq|(?:ld|st)[1-4]r?\t).*$/m;

/** Only the operations are compiled to the end, the engine around them is needed for its declarations. */
async function compile(target: Target, list: string): Promise<Compiled> {
  const folder = mkdtempSync(join(tmpdir(), "stencils-"));
  try {
    const [listFile, whole, small, assembly, object] = ["t2_list.h", "whole.ll", "small.ll", "stencils.s", "stencils.o"].map(name => join(folder, name));
    writeFileSync(listFile, list);
    const engine = resolve(here, "../engine/quickjs.c");
    const flags = [...FLAGS, ...target.flags];
    const source = [...FLAGS_OF_C, ...foldersOfHeaders(target), `-DT2_LIST_FILE="${listFile}"`, engine];
    await run(["clang", ...flags, "-Xclang", "-disable-llvm-passes", "-S", "-emit-llvm", ...source, "-o", whole]);
    writeFileSync(whole, withHoles(readFileSync(whole, "utf8")));
    await run(["opt", "-passes=internalize,globaldce", "-S", whole, "-o", small]);
    await run(["clang", ...flags, "-x", "ir", "-S", small, "-o", assembly]);
    const text = readFileSync(assembly, "utf8");
    if (/^\.?L_?\.str/m.test(text)) throw new Error("an operation has a text in it");
    if (WHOLE.test(text)) throw new Error(`an operation moves 16 bytes at once: ${WHOLE.exec(text)![0].trim()}. A value moves in two halves`);
    const adapted = target.adapt?.(text);
    if (adapted) writeFileSync(assembly, adapted.assembly);
    await run(["clang", ...flags, "-c", assembly, "-o", object]);
    return { object: target.read(readFileSync(object)), frame: adapted?.frame };
  } finally {
    rmSync(folder, { recursive: true });
  }
}

/** The names after `T2_HOLE_`, in the order of `T2_IS_A` and those after it in `t2_native.h`. No operation names the constants, they are found. */
const OPERANDS = ["A", "B", "D", "X", "P", "NEXT", "JUMP", "CALL", "CONSTANT", "SIDE"].map(name => `T2_HOLE_${name}`);
const IS_NUMBER = 4;
const IS_NEXT = 5;
const IS_CONSTANT = 8;
const FIRST_ADDRESS = 16;

/** Collects the stencils of all operations. Equal ones, and equal constants, are there once. */
class Stencils {
  code: number[] = [];
  holes: Hole[] = [];
  addresses: string[] = [];
  constants: number[] = [];
  readonly #constantAt = new Map<string, number>();
  readonly #seen = new Map<string, { start: number; firstHole: number }>();

  constructor(
    readonly object: ObjectFile,
    readonly processor: Processor,
  ) {}

  #address(name: string): number {
    if (!this.addresses.includes(name)) this.addresses.push(name);
    return FIRST_ADDRESS + this.addresses.indexOf(name);
  }

  #constant(section: number, start: number, size: number): number {
    const key = `${section}:${start}`;
    let offset = this.#constantAt.get(key);
    if (offset === undefined) {
      while (this.constants.length % 16) this.constants.push(0);
      offset = this.constants.length;
      this.#constantAt.set(key, offset);
      this.constants.push(...this.object.sections[section].bytes.subarray(start, start + size));
    }
    return offset;
  }

  /** What belongs into a hole, and what is added to it. */
  #value(operation: string, { symbol, addend, behind }: Relocation): { what: number; addend: number } {
    const name = symbol.name.replace(/^T2_FAR_/, "");
    if (OPERANDS.includes(name)) return { what: OPERANDS.indexOf(name), addend };
    if (symbol.section === undefined) return { what: this.#address(name), addend };
    const offset = symbol.value + addend + behind;
    const callee = this.object.functionAt(symbol.section, offset);
    if (callee) return { what: this.#address(callee), addend: -behind };
    const size = this.object.sizeOfConstants(symbol.section);
    if (!size) throw new Error(`${operation}: refers to ${this.object.sections[symbol.section].name}`);
    const inside = offset % size;
    return { what: IS_CONSTANT, addend: this.#constant(symbol.section, offset - inside, size) + inside - behind };
  }

  /** A row of `t2_stencils` for the operation that is this function. A jump to the next operation at the very end is left out. */
  add(operation: string, name: string): string {
    const part = this.object.part(name);
    const values = part.relocations.map(relocation => ({ ...relocation, ...this.#value(operation, relocation) }));
    values.sort((a, b) => a.at - b.at);
    let code = Buffer.from(part.bytes);
    let holes: Hole[];
    try {
      holes = this.processor.holes(
        code,
        values.map(value => ({ ...value, isNumber: value.what < IS_NUMBER })),
      );
    } catch (error) {
      throw new Error(`${operation}: ${(error as Error).message}`);
    }
    const isSmall = (hole: Hole) => hole.at < 1 << 10 && hole.what < 1 << 6 && hole.kind < 1 << 3 && hole.addend >= -(1 << 12) && hole.addend < 1 << 12;
    if (!holes.every(isSmall)) throw new Error(`${operation}: something does not fit into the bits of T2Hole`);
    const last = holes.at(-1);
    const jump = last?.what === IS_NEXT ? this.processor.sizeOfLastJump(code, last) : 0;
    if (jump) {
      code = code.subarray(0, -jump);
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

function stencilsOf({ object, frame }: Compiled, name: string, { processor }: Target, names: string[]): string {
  const stencils = new Stencils(object, processor);
  const rows: string[] = [];
  const forms = [0, 1, 2, 3].map(form =>
    names.map(name => {
      const row = stencils.add(name, `t2_form${form}_${name}`);
      if (!rows.includes(row)) rows.push(row);
      return `        [T2O_${name}] = ${rows.indexOf(row)},`;
    }),
  );
  if (rows.length > 256) throw new Error("a byte is not enough for the number of a stencil");
  const layout = object.part("t2_layout").bytes;
  const expressions = layoutExpressions();
  if (layout.length !== 4 * expressions.length) throw new Error("t2_layout.h was not read right");
  const { code, holes, addresses, constants } = stencils;
  const heading = `/// Written by stencils.ts. The machine code of the operations in t2_ops.h for ${name}, with the places that are filled in.`;
  return `${heading}
#if __clang_major__ != ${COMPILER} || defined(__apple_build_version__)
#error "the code of clang ${COMPILER} is called by a compiler that may pass arguments in other registers"
#endif
${frame ? `#define T2_FRAME ${frame}\n` : ""}#define T2_SAME(expression, value) _Static_assert((expression) == (value), "the engine has changed: run src/quickjs/jit/stencils.ts")
${expressions.map((expression, i) => `T2_SAME(${expression}, ${layout.readInt32LE(4 * i)});`).join("\n")}
static const uint8_t t2_stencil_code[${code.length}] = {
${inRows(code, 32, byte => `${byte},`)}
};
/// Offset in the operation, what goes there (below 16: an operand, above: an address of the runtime), how it is written, what is added.
static const T2Hole t2_stencil_holes[${holes.length}] = {
${inRows(holes, 6, hole => `{ ${hole.at}, ${hole.what}, ${hole.kind}, ${hole.addend} },`, " ")}
};
static const _Alignas(16) uint8_t t2_stencil_constants[${Math.max(1, constants.length)}] = { ${constants.join(", ") || 0} };
static const void *const t2_stencil_addresses[] = {
${addresses.map(name => `    (const void *)${name},`).join("\n")}
};
static const T2Stencil t2_stencils[${rows.length}] = {
${inRows(rows, 4, row => `${row},`, " ")}
};
/// Which of them an operation is. The first number says which operands it takes over: 1 for the first, 2 for the second.
static const uint8_t t2_forms[4][T2O_COUNT] = {
${forms.map(form => `    {\n${form.join("\n")}\n    },`).join("\n")}
};
`;
}

const words = process.argv.slice(2);
const checks = words.includes("--check");
const chosen = words.filter(word => word !== "--check");
for (const name of chosen) if (!TARGETS[name]) throw new Error(`no target ${name}, there are ${Object.keys(TARGETS).join(", ")}`);
for (const tool of ["clang", "opt"]) if (majorOf(tool) !== COMPILER) stop(`${tool} ${COMPILER} is needed`);
const targets = chosen.length ? chosen : Object.keys(TARGETS);
for (const name of targets) foldersOfHeaders(TARGETS[name]);
const names = operations();
const list = listOf(names);
const files = [
  ["t2_list.h", list],
  ...(await Promise.all(
    targets.map(async name => [
      `t2_stencils_${name}.h`,
      stencilsOf(await compile(TARGETS[name], list), name, TARGETS[name], names),
    ]),
  )),
];
let stale = false;
for (const [name, text] of files) {
  const isSame = (await Bun.file(at(name)).exists()) && readFileSync(at(name), "utf8") === text;
  if (isSame) continue;
  stale = true;
  if (checks) console.error(`${name} is not what the operations give: run src/quickjs/jit/stencils.ts without --check`);
  else {
    writeFileSync(at(name), text);
    console.log(`${name} written`);
  }
}
if (!stale || !checks) console.log(`${names.length} operations for ${targets.join(", ")} are up to date`);
process.exitCode = checks && stale ? 1 : 0;

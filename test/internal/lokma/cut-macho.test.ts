import { describe, expect, test } from "bun:test";
import { bunEnv, isLinux, tempDir } from "harness";
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { registersWrittenIn, waysWithoutReference } from "../../../scripts/build/lokma/cut-arm64.ts";
import { readMachOTables } from "../../../scripts/build/lokma/cut-macho.ts";
import { Kind, type Reference } from "../../../scripts/build/lokma/cut-tables.ts";
import { MachOImage } from "../../../scripts/build/lokma/macho-image.ts";
import { readMachOGraph } from "../../../scripts/build/trim/macho-graph.ts";

const clang = Bun.which("clang");
const lld = Bun.which("ld64.lld");
const canLink = isLinux && clang !== null && lld !== null;

const library = `--- !tapi-tbd
tbd-version: 4
targets: [ arm64-macos ]
install-name: '/usr/lib/libSystem.B.dylib'
exports:
  - targets: [ arm64-macos ]
    symbols: [ _puts, dyld_stub_binder, __tlv_bootstrap ]
...
`;

const files = {
  "library.tbd": library,
  "exported.txt": "_plus\n",
  "one.c": `
int puts(const char *);
extern const char *const names[];
extern int (*const functions[])(int);
extern int shared;
static __thread int own = 5;
static double scaled(double x) { return x * 1.61803398875; }
__attribute__((noinline)) static int inner(int x) { puts("from inside"); return own++ + x; }
__attribute__((used)) static void marked(void)
{
  __asm__("2:\\n.pushsection __DWARF,__lokma_marks,regular,debug\\n.p2align 3\\n.quad 2b\\n.quad _shared\\n.quad 7\\n.popsection");
}
int main(int argc, char **argv) {
  puts(names[argc]);
  marked();
  return functions[argc](inner(argc)) + shared + (int)scaled(argc);
}
`,
  "two.c": `
int shared = 42;
static int twice(int x) { return x * 2; }
int plus(int x) { return x + shared; }
const char *const names[] = { "twice", "plus" };
int (*const functions[])(int) = { twice, plus };
`,
};

async function run(cmd: string[], cwd: string) {
  await using proc = Bun.spawn({ cmd, cwd, env: bunEnv, stdout: "pipe", stderr: "pipe" });
  const [stderr, exitCode] = await Promise.all([proc.stderr.text(), proc.exited]);
  expect({ stderr: exitCode === 0 ? "" : stderr, exitCode }).toEqual({ stderr: "", exitCode: 0 });
}

async function link(folder: string, more: string[] = []) {
  const sources = ["one.c", "two.c", ...more];
  const objects = sources.map(name => name.replace(/\.\w$/, ".o"));
  await Promise.all(
    sources.map((name, index) =>
      run([clang!, "--target=arm64-apple-macosx13.0", "-Oz", "-c", name, "-o", objects[index]!], folder),
    ),
  );
  const version = ["-platform_version", "macos", "13.0", "15.0"];
  const flags = ["-dead_strip", "-ignore_optimization_hints", "-adhoc_codesign", "-exported_symbols_list", "exported.txt"];
  const inputs = [...objects, "library.tbd"];
  await run([lld!, "-arch", "arm64", ...version, ...flags, "-map", "program.map", "-o", "program", ...inputs], folder);
  const [executable, map] = [join(folder, "program"), join(folder, "program.map")];
  return () => {
    const text = readFileSync(map, "latin1");
    writeFileSync(map, text.replace(/^(\[\s*\d+\] )(\w+\.o)$/gm, (_, head, name) => head + join(folder, name)));
    const reading = readMachOGraph(executable, map, [], join(folder, "exported.txt"));
    return readMachOTables(new MachOImage(executable), map, reading.graph);
  };
}

type Tables = Awaited<ReturnType<Awaited<ReturnType<typeof link>>>>;

const nodeOf = ({ graph }: Tables, name: string) => {
  const node = graph.names.findIndex(names => names.includes(name));
  expect(node).toBeGreaterThanOrEqual(0);
  return node;
};

const targetsOf = (tables: Tables, name: string, kind: number) =>
  tables.references[nodeOf(tables, name)]!.filter((reference: Reference) => reference.kind === kind).map(
    ({ target }: Reference) => tables.graph.names[target]![0],
  );

describe.if(canLink)("the tables for a cut of a Mach-O executable", () => {
  test("have every reference of code, data, marks and the linker's own sections", async () => {
    using dir = tempDir("cut-macho", files);
    const tables = (await link(String(dir)))();
    tables.failures.throwIfAny();
    const { graph, references } = tables;
    expect(targetsOf(tables, "main", Kind.Branch26)).toContain("inner");
    expect(targetsOf(tables, "main", Kind.Page21)).toEqual(expect.arrayContaining(["names", "functions", "shared"]));
    expect(targetsOf(tables, "inner", Kind.Page21)).toContain("own");
    expect(targetsOf(tables, "functions", Kind.Absolute64)).toEqual(["twice", "plus"]);
    for (const name of ["main", "marked"]) {
      const marks = references[nodeOf(tables, name)]!.flatMap(({ mark }) => mark ?? []);
      expect(marks).toEqual([{ name: "shared", number: 7 }]);
    }
    expect(graph.output[nodeOf(tables, "main")]).toBe(".text");
    expect(graph.output[nodeOf(tables, "names")]).toBe(".rodata");
    expect(graph.isRoot[nodeOf(tables, "main")]).toBe(1);
    expect(graph.isExported[nodeOf(tables, "plus")]).toBe(1);
  });

  for (const [what, code, reason] of [
    ["a call", ".inst 0x94000040\nret", /a way to 0x[0-9a-f]+ without a reference/],
    ["a branch under a condition", ".inst 0x54000800\nret", /a way to 0x[0-9a-f]+ without a reference/],
    ["a page", ".inst 0x90000000\nret", /a page without a reference/],
    ["the place in a page", "adrp x0, _shared@PAGE\n.inst 0xb9400000\nret", /the place in a page without a reference/],
  ] as const) {
    test(`are refused when ${what} leads out of a function and no relocation says so`, async () => {
      const hidden = `.text\n.globl _hidden\n.p2align 2\n_hidden:\n${code}\n.subsections_via_symbols\n`;
      const calls = files["one.c"].replace("  marked();", "  marked(); hidden();").replace("int main", "void hidden(void);\nint main");
      using dir = tempDir("cut-macho-hidden", { ...files, "one.c": calls, "three.s": hidden });
      const tables = (await link(String(dir), ["three.s"]))();
      expect(() => tables.failures.throwIfAny()).toThrow(reason);
    });
  }

  test("name the item that a distance in a table means, and not its neighbor", async () => {
    const item = (name: string, text: string) => `.globl _${name}\n.private_extern _${name}\n_${name}: .ascii "${text}"\n`;
    const items = ["first", "second", "third"];
    const table = `.balign 4\n.globl _table\n.private_extern _table\n_table: .long 3\n${items.map(name => `.long _${name} - .\n`).join("")}`;
    const data = `.section __TEXT,__const\n${items.map(name => item(name, name + "'s bytes")).join("")}${table}.subsections_via_symbols\n`;
    const loads = files["one.c"]
      .replace("extern int shared;", "extern int shared;\nextern const int table[];")
      .replace("return functions", "return table[argc] + functions");
    using dir = tempDir("cut-macho-distances", { ...files, "one.c": loads, "items.s": data });
    const tables = (await link(String(dir), ["items.s"]))();
    tables.failures.throwIfAny();
    expect(targetsOf(tables, "table", Kind.Relative32)).toEqual(items);
  });

  test("are refused when the executable does not have what an object says", async () => {
    using dir = tempDir("cut-macho-damaged", files);
    const read = await link(String(dir));
    const tables = read();
    const executable = join(String(dir), "program");
    const file = readFileSync(executable);
    const main = tables.graph.address[nodeOf(tables, "main")]!;
    const call = tables.references[nodeOf(tables, "main")]!.find(
      ({ kind, target }) => kind === Kind.Branch26 && target === nodeOf(tables, "inner"),
    )!;
    const at = main - 0x100000000 + call.offset;
    file.writeUInt32LE(file.readUInt32LE(at) + 1, at);
    writeFileSync(executable, file);
    expect(() => read().failures.throwIfAny()).toThrow(/it branches to 0x[0-9a-f]+, expected/);
  });
});

describe("the registers that an instruction of arm64 writes", () => {
  test.each([
    ["str x9, [x1]", 0xf9000029, []],
    ["str x9, [x1, x2]", 0xf8226829, []],
    ["stur x9, [x1, #-8]", 0xf81f8029, []],
    ["strb w9, [x1, x2]", 0x38226829, []],
    ["str x9, [x1, #8]!", 0xf8008c29, [1]],
    ["str x9, [x1], #8", 0xf8008429, [1]],
    ["stp x9, x10, [x1]", 0xa9002829, []],
    ["stnp x9, x10, [x1]", 0xa8002829, []],
    ["stp x9, x10, [x1, #-16]!", 0xa9bf2829, [1]],
    ["stp x9, x10, [x1], #16", 0xa8812829, [1]],
    ["str q9, [x1]", 0x3d800029, []],
    ["str q9, [x1], #16", 0x3c810429, [1]],
    ["stp q9, q10, [x1]", 0xad002829, []],
    ["stp d9, d10, [x1, #-16]!", 0x6dbf2829, [1]],
    ["ldr x9, [x1]", 0xf9400029, [9]],
    ["ldr x9, [x1, x2]", 0xf8626829, [9]],
    ["ldur x9, [x1, #-8]", 0xf85f8029, [9]],
    ["ldrsw x9, [x1, #4]", 0xb9800429, [9]],
    ["ldrsb w9, [x1, x2]", 0x38e26829, [9]],
    ["ldr x9, [x1], #8", 0xf8408429, [1, 9]],
    ["ldr x9, [x1, #8]!", 0xf8408c29, [1, 9]],
    ["ldp x9, x10, [x1]", 0xa9402829, [9, 10]],
    ["ldp x9, x10, [x1], #16", 0xa8c12829, [1, 9, 10]],
    ["ldpsw x9, x10, [x1]", 0x69402829, [9, 10]],
    ["ldr q9, [x1]", 0x3dc00029, []],
    ["ldr d9, [x1, x2]", 0xfc626829, []],
    ["ldp q9, q10, [x1]", 0xad402829, []],
    ["ldp q9, q10, [x1], #32", 0xacc12829, [1]],
    ["prfm pldl1keep, [x1]", 0xf9800020, []],
    ["prfm pldl1keep, [x1, x2]", 0xf8a26820, []],
    ["stlr x9, [x1]", 0xc89ffc29, [31]],
    ["stxr w8, x9, [x1]", 0xc8087c29, [8]],
    ["stlxr w8, x9, [x1]", 0xc808fc29, [8]],
    ["ldxr x9, [x1]", 0xc85f7c29, [9, 31]],
    ["ldar x9, [x1]", 0xc8dffc29, [9, 31]],
    ["ldxp x9, x10, [x1]", 0xc87f2829, [9, 10, 31]],
    ["cas x8, x9, [x1]", 0xc8a87c29, [8]],
    ["swp x8, x9, [x1]", 0xf8288029, [9]],
    ["ldadd x8, x9, [x1]", 0xf8280029, [9]],
    ["ldaddal x8, x9, [x1]", 0xf8e80029, [9]],
    ["ldapr x9, [x1]", 0xf8bfc029, [9]],
    ["ld1 {v9.16b}, [x1]", 0x4c407029, []],
    ["ld1 {v9.16b}, [x1], #16", 0x4cdf7029, [1]],
    ["st1 {v9.16b}, [x1]", 0x4c007029, []],
    ["add x9, x1, #8", 0x91002029, [9]],
    ["mov x9, x1", 0xaa0103e9, [9]],
  ] as [string, number, number[]][])("%s", (_, word, registers) => {
    expect([...new Set(registersWrittenIn(word))].sort((a, b) => a - b)).toEqual(registers);
  });

  test.each([
    ["str x9, [x1]", 0xf9000029],
    ["str x9, [x1, x2]", 0xf8226829],
    ["stur x9, [x1, #-8]", 0xf81f8029],
    ["stp x9, x10, [x1]", 0xa9002829],
    ["ldr q9, [x1]", 0x3dc00029],
  ])("the page of a register is still known behind %s", (_, word) => {
    const code = Buffer.from(new Uint32Array([0x90000009, word, 0xf9400129]).buffer);
    expect([...waysWithoutReference(code, 0x1000, new Map([[0, Kind.Page21]]))]).toEqual([[8, "the place in a page"]]);
  });
});

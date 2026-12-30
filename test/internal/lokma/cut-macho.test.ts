import { describe, expect, test } from "bun:test";
import { bunEnv, isLinux, tempDir } from "harness";
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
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

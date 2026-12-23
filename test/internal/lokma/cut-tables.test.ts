import { describe, expect, test } from "bun:test";
import { bunEnv, isLinux, tempDir } from "harness";
import { closeSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { zstdDecompressSync } from "node:zlib";
import { writeCutTables } from "../../../scripts/build/lokma/cut-tables.ts";
import { openElf } from "../../../scripts/build/trim/elf-file.ts";
import { readElfGraph } from "../../../scripts/build/trim/elf-graph.ts";

const clang = Bun.which("clang");
const lld = Bun.which("ld.lld");
const canLink = isLinux && process.arch === "x64" && clang !== null && lld !== null;

const mark = 4;
const compileFlags = ["-O1", "-ffunction-sections", "-fdata-sections", "-fno-pic", "-fno-asynchronous-unwind-tables"];

interface Program {
  objects: string[];
  objectFlags?: Record<string, string[]>;
  linkFlags?: string[];
  shared?: string;
}

async function run(cmd: string[], cwd: string) {
  await using proc = Bun.spawn({ cmd, cwd, env: bunEnv, stdout: "pipe", stderr: "pipe" });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  expect({ stderr: exitCode === 0 ? "" : stderr, exitCode }).toEqual({ stderr: "", exitCode: 0 });
  return stdout + stderr;
}

async function link(folder: string, { objects: names, objectFlags = {}, linkFlags = [], shared }: Program) {
  const objects = await Promise.all(
    names.map(async name => {
      const object = join(folder, `${name}.o`);
      await run([clang!, ...compileFlags, ...(objectFlags[name] ?? []), "-c", `${name}.c`, "-o", object], folder);
      return object;
    }),
  );
  const libraries: string[] = [];
  if (shared !== undefined) {
    const library = join(folder, "libshared.so");
    await run([clang!, `--ld-path=${lld}`, "-shared", "-fPIC", "-nostdlib", `${shared}.c`, "-o", library], folder);
    libraries.push(library);
  }
  const executable = join(folder, "program");
  const map = join(folder, "program.map");
  const flags = [`--ld-path=${lld}`, "-nostdlib", "-no-pie", "-Wl,--gc-sections", "-Wl,--icf=all"];
  const reports = [`-Wl,-Map=${map}`, "-Wl,--print-icf-sections"];
  const log = await run(
    [clang!, ...objects, ...libraries, ...flags, ...reports, ...linkFlags, "-o", executable],
    folder,
  );
  return {
    executable,
    addressOf(object: string, section: string) {
      const lines = readFileSync(map, "latin1").split("\n");
      const line = lines.find(line => line.includes(`${object}:(${section}`));
      expect(line).toBeDefined();
      return parseInt(line!.trim().split(/\s+/)[0]!, 16);
    },
    writeTables() {
      const { graph } = readElfGraph(executable, map, log);
      writeCutTables(graph, executable, log);
    },
  };
}

function patch(executable: string, address: number, value: number) {
  const elf = openElf(executable, "r")!;
  closeSync(elf.fd);
  const section = elf.sections.find(
    section => (section.flags & 2) !== 0 && address >= section.address && address < section.address + section.size,
  )!;
  const file = readFileSync(executable);
  file.writeBigUInt64LE(BigInt(value), section.offset + address - section.address);
  writeFileSync(executable, file);
}

function wordAt(executable: string, address: number) {
  const elf = openElf(executable, "r")!;
  closeSync(elf.fd);
  const section = elf.sections.find(
    section => (section.flags & 2) !== 0 && address >= section.address && address < section.address + section.size,
  )!;
  return Number(readFileSync(executable).readBigUInt64LE(section.offset + address - section.address));
}

function stream(data: Buffer) {
  let at = 0;
  const number = () => {
    let value = 0;
    for (let scale = 1; ; scale *= 128) {
      const byte = data[at++]!;
      value += (byte & 127) * scale;
      if (byte < 128) return value;
    }
  };
  return {
    number,
    signed() {
      const value = number();
      return value % 2 === 0 ? value / 2 : -(value + 1) / 2;
    },
    take: (length: number) => data.subarray(at, (at += length)),
    rest: () => data.subarray(at),
  };
}

function readTables(executable: string) {
  const file = readFileSync(executable + ".cut");
  const packed = Number(file.readBigUInt64LE(file.length - 24));
  const lengths = stream(zstdDecompressSync(file.subarray(file.length - 32 - packed, file.length - 32)));
  const sizes = Array.from({ length: lengths.number() }, () => lengths.number());
  let rest = lengths.rest();
  const [names, output, gap, size, alignment, count, offset, kind, target] = sizes.map(length => {
    const part = stream(rest.subarray(0, length));
    rest = rest.subarray(length);
    return part;
  });
  const sections = names!.number();
  let end = 0;
  return Array.from({ length: sections }, (_, index) => {
    output!.number();
    alignment!.number();
    const address = end + gap!.signed();
    end = address + size!.number();
    let place = 0;
    const references = Array.from({ length: count!.number() }, () => {
      place += offset!.number();
      return { offset: place, kind: kind!.take(1)[0]!, target: index + target!.signed() };
    });
    return { address, references };
  });
}

const marking = (name: string, before = "") => `
  __attribute__((noinline)) int needs(void) {
    __asm__ volatile("${before}.reloc ., R_X86_64_NONE, ${name}");
    return 1;
  }
  void _start(void) {
    needs();
    for (;;) {}
  }
`;

const pointers = {
  main: `
    extern int other_value;
    extern const char *other_text(void);
    int *pointer = &other_value;
    const char *text = "a text that two objects have";
    void _start(void) {
      *pointer += text[0] + other_text()[0];
      for (;;) {}
    }
  `,
  other: `
    int other_value = 1;
    const char *other_text(void) {
      return "a text that two objects have";
    }
  `,
};

const throughTheTable = {
  main: `
    extern int other_value;
    int another_value = 2;
    void _start(void) {
      int *address;
      __asm__ volatile("movq other_value@GOTPCREL(%%rip), %0" : "=r"(address));
      *address += another_value;
      for (;;) {}
    }
  `,
  other: "int other_value = 1;",
};

describe.concurrent.skipIf(!canLink)("tables for a cut", () => {
  test("a mark on a name of another object is in the tables", async () => {
    using dir = tempDir("cut-tables-mark", {
      "main.c": marking("marked_function"),
      "other.c": "int marked_function(void) { return 2; }",
    });
    const program = await link(String(dir), { objects: ["main", "other"] });
    program.writeTables();
    const sections = readTables(program.executable);
    const indexAt = (address: number) => sections.findIndex(section => section.address === address);
    const source = sections[indexAt(program.addressOf("main.o", ".text.needs"))]!;
    const target = indexAt(program.addressOf("other.o", ".text.marked_function"));
    expect(source.references.filter(reference => reference.kind === mark)).toEqual([
      { offset: expect.any(Number), kind: mark, target },
    ]);
  });

  test("a mark on a name that nobody defines fails", async () => {
    const source = marking("nobody", ".weak nobody\\n");
    using dir = tempDir("cut-tables-nobody", { "main.c": source });
    const program = await link(String(dir), { objects: ["main"] });
    expect(() => program.writeTables()).toThrow(/a mark needs one section, the name is at \[\]/);
  });

  test("a mark on a name that has two addresses fails", async () => {
    using dir = tempDir("cut-tables-twice", {
      "main.c": marking("marked_function"),
      "other.c": "int marked_function(void) { return 2; }",
      "third.c": `
        __attribute__((noinline)) static int marked_function(void) { return 3; }
        int (*const third_pointer)(void) __attribute__((used, retain)) = marked_function;
      `,
    });
    const program = await link(String(dir), { objects: ["main", "other", "third"] });
    expect(() => program.writeTables()).toThrow(/a mark needs one section, the name is at \[0x\w+,0x\w+\]/);
  });

  test.each([
    ["by one byte", (value: number) => value + 1],
    ["into the merged texts", (_: number, merged: number) => merged],
  ])("a reference of the linked file that was changed %s fails", async (_, change) => {
    using dir = tempDir("cut-tables-changed", { "main.c": pointers.main, "other.c": pointers.other });
    const program = await link(String(dir), { objects: ["main", "other"] });
    program.writeTables();
    const pointer = program.addressOf("main.o", ".data.pointer");
    const merged = program.addressOf("<internal>", ".rodata.str");
    patch(program.executable, pointer, change(wordAt(program.executable, pointer), merged));
    expect(() => program.writeTables()).toThrow(/main\.o:\(\.data\.pointer\).*stands for/);
  });

  test("an entry of the global offset table with a wrong address fails", async () => {
    using dir = tempDir("cut-tables-entry", { "main.c": throughTheTable.main, "other.c": throughTheTable.other });
    const program = await link(String(dir), { objects: ["main", "other"], linkFlags: ["-Wl,--no-relax"] });
    program.writeTables();
    const elf = openElf(program.executable, "r")!;
    closeSync(elf.fd);
    const table = elf.sections.find(section => section.name === ".got")!;
    expect(wordAt(program.executable, table.address)).toBe(program.addressOf("other.o", ".data.other_value"));
    patch(program.executable, table.address, program.addressOf("main.o", ".data.another_value"));
    expect(() => program.writeTables()).toThrow(/the table holds 0x\w+, expected/);
  });

  test("an entry that the dynamic linker fills with a variable that was copied is understood", async () => {
    using dir = tempDir("cut-tables-copied", {
      "main.c": `
        extern int shared_number;
        __attribute__((noinline)) int direct(void) {
          return shared_number;
        }
        void _start(void) {
          int *address;
          __asm__ volatile("movq shared_number@GOTPCREL(%%rip), %0" : "=r"(address));
          *address += direct();
          for (;;) {}
        }
      `,
      "shared.c": "int shared_number = 5;",
    });
    const program = await link(String(dir), { objects: ["main"], shared: "shared" });
    const elf = openElf(program.executable, "r")!;
    closeSync(elf.fd);
    const table = elf.sections.find(section => section.name === ".got")!;
    expect(wordAt(program.executable, table.address)).toBe(0);
    program.writeTables();
  });

  test("a reference that leads to the entry of another import fails", async () => {
    using dir = tempDir("cut-tables-imports", {
      "main.c": `
        void _start(void) {
          void *first, *second;
          __asm__ volatile("movq first_import@GOTPCREL(%%rip), %0" : "=r"(first));
          __asm__ volatile("movq second_import@GOTPCREL(%%rip), %0" : "=r"(second));
          for (;;) __asm__ volatile("" : : "r"(first), "r"(second));
        }
      `,
      "shared.c": "void first_import(void) {} void second_import(void) {}",
    });
    const program = await link(String(dir), { objects: ["main"], shared: "shared" });
    program.writeTables();
    const elf = openElf(program.executable, "r")!;
    closeSync(elf.fd);
    const { address } = elf.sections.find(section => section.name === ".rela.dyn")!;
    const [first, second] = [address, address + 24].map(place => wordAt(program.executable, place));
    patch(program.executable, address, second!);
    patch(program.executable, address + 24, first!);
    expect(() => program.writeTables()).toThrow(/the dynamic linker writes the address of \w+_import into the table/);
  });

  test("a thread local that the linker made initial-exec fails", async () => {
    using dir = tempDir("cut-tables-thread-local", {
      "main.c": `
        extern __thread int shared_value;
        void _start(void) {
          shared_value++;
          for (;;) {}
        }
      `,
      "shared.c": "__thread int shared_value = 1; void *__tls_get_addr(void *index) { return index; }",
    });
    const program = await link(String(dir), {
      objects: ["main"],
      objectFlags: { main: ["-fPIC", "-ftls-model=global-dynamic"] },
      shared: "shared",
    });
    expect(() => program.writeTables()).toThrow(/a thread local that became initial-exec/);
  });
});

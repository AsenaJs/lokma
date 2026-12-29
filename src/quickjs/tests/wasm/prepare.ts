/**
 * Compiles `programs.c` for wasm32 and writes the module as `programs.h` for `../wasm.c`, with the texts of the scripts and of what they have
 * to print. Without `wasm-ld` the module is empty, and the unit says that it has skipped the programs.
 */
import { existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";

const out = process.argv[2];
mkdirSync(out, { recursive: true });
const module = join(out, "programs.wasm");
let bytes: number[] = [];
if (Bun.which("wasm-ld")) {
  const { exitCode, stderr } = Bun.spawnSync([
    "clang",
    "--target=wasm32",
    "-O2",
    "-nostdlib",
    "-ffreestanding",
    "-Wall",
    "-fno-builtin",
    "-mbulk-memory",
    "-mmultivalue",
    "-mreference-types",
    "-mno-simd128",
    "-Wl,--no-entry",
    "-Wl,--growable-table",
    "-Wl,-z,stack-size=1048576",
    "-o",
    module,
    join(import.meta.dir, "programs.c"),
  ]);
  if (exitCode !== 0) {
    console.error(stderr.toString());
    process.exit(1);
  }
  if (existsSync(module)) bytes = [...readFileSync(module)];
} else {
  console.log("no wasm-ld here, the programs are not compiled");
}
const asBytes = (name: string, content: number[]) =>
  `static const uint8_t ${name}[] = { ${[...content, 0].join(",")} };\nstatic const size_t ${name}_size = ${content.length};\n`;
const texts = {
  interface_js: "interface.js",
  vectors_js: "vectors.js",
  expected_vectors_txt: "expected-vectors.txt",
  random_js: "random.js",
  expected_txt: "expected.txt",
  random_tsv: "random.tsv",
};
writeFileSync(
  join(out, "programs.h"),
  asBytes("programs", bytes) +
    Object.entries(texts)
      .map(([name, file]) => asBytes(name, [...readFileSync(join(import.meta.dir, file))]))
      .join(""),
);

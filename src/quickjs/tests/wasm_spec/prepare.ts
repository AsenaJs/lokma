/**
 * Unpacks the tests of the specification for `../wasm_spec.c` and writes `spec.h`: the names of the files, the large ones first, and the script
 * that reads them.
 */
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";

const out = process.argv[2];
mkdirSync(out, { recursive: true });
const files: { path: string; size: number }[] = [];
for (const archive of ["core", "simd"]) {
  const tar = Bun.zstdDecompressSync(readFileSync(join(import.meta.dir, archive + ".tar.zst")));
  const text = (from: number, size: number) =>
    tar
      .subarray(from, from + size)
      .toString("latin1")
      .replace(/\0.*$/s, "");
  for (let at = 0; at < tar.length && tar[at] !== 0;) {
    const size = parseInt(text(at + 124, 12), 8);
    const path = join(out, text(at, 100));
    writeFileSync(path, tar.subarray(at + 512, at + 512 + size));
    files.push({ path, size });
    at += 512 + Math.ceil(size / 512) * 512;
  }
}
files.sort((a, b) => b.size - a.size);
const reader = [...readFileSync(join(import.meta.dir, "../wasm/wast.js")), 0];
writeFileSync(
  join(out, "spec.h"),
  `static const struct { const char *path; int size; } files[] = {\n${files.map(({ path, size }) => `    { ${JSON.stringify(path)}, ${size} },\n`).join("")}};\n` +
    `static const uint8_t wast_js[] = { ${reader.join(",")} };\n`,
);

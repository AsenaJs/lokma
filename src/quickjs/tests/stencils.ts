/**
 * Checks that `jit/stencils.ts` stops with a word and with exit code 1 when a tool is missing or fails. If it did not, the machine code
 * would stay the old one beside an engine that has changed.
 *
 * It hands the script a `PATH` with nothing in it but clang, opt and a Zig that does what each case says.
 */
import { chmodSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, symlinkSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

if (process.platform === "win32") {
  console.log("skip  the cases of stencils.ts: they need programs that are shell scripts");
  process.exit(0);
}
const jit = join(import.meta.dirname, "../jit");
const written = () => readdirSync(jit).filter(name => /^t2_(list|stencils_.*)\.h$/.test(name)).map(name => readFileSync(join(jit, name), "utf8")).join();
const folder = mkdtempSync(join(tmpdir(), "no-zig-"));
const cases: { name: string; tools: string[]; zig?: string; says: RegExp }[] = [
  { name: "Zig fails", tools: ["clang", "opt"], zig: 'echo "error: unable to open the cache" >&2\nexit 1', says: /unable to open the cache.*ZIG_GLOBAL_CACHE_DIR/ },
  { name: "Zig fails after it has answered", tools: ["clang", "opt"], zig: "echo '.lib_dir = \"/\"'\nexit 3", says: /exit code 3/ },
  { name: "Zig says something else", tools: ["clang", "opt"], zig: "echo nothing", says: /no lib_dir/ },
  { name: "the headers are missing", tools: ["clang", "opt"], zig: `echo '.lib_dir = "${folder}"'`, says: /no C headers in .*libc.include/ },
  { name: "there is no Zig", tools: ["clang", "opt"], says: /no zig in PATH/ },
  { name: "there is no opt", tools: ["clang"], says: /opt \d+ is needed/ },
];
let failures = 0;
try {
  const before = written();
  for (const [index, { name, tools, zig, says }] of cases.entries()) {
    const path = join(folder, String(index));
    mkdirSync(path);
    for (const tool of tools) symlinkSync(Bun.which(tool)!, join(path, tool));
    if (zig) {
      writeFileSync(join(path, "zig"), `#!/bin/sh\n${zig}\n`);
      chmodSync(join(path, "zig"), 0o755);
    }
    for (const words of [[], ["--check"]]) {
      const { exitCode, stdout, stderr } = Bun.spawnSync([process.execPath, join(jit, "stencils.ts"), ...words], { env: { ...process.env, PATH: path } });
      const said = stderr.toString().trim();
      if (exitCode === 1 && !stdout.length && says.test(said) && said.endsWith("the machine code is still the old one")) continue;
      failures++;
      console.error(`FAIL  ${name} ${words.join(" ")}: exit code ${exitCode}, it says: ${said || stdout.toString()}`);
    }
  }
  if (written() !== before) {
    failures++;
    console.error("FAIL  a file of the machine code has changed");
  }
} finally {
  rmSync(folder, { recursive: true });
}
if (!failures) console.log(`stencils.ts stops in ${cases.length} cases`);
process.exitCode = failures ? 1 : 0;

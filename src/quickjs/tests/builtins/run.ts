/**
 * Bundles src/js for quickjs-ng, compiles every text in the engine of this tree, runs the files of `cases` there, from the
 * texts and from their bytecode, and in the bun that runs this script, and compares what they print.
 *
 *     . "$LOKMA/tools/env.sh" && bun src/quickjs/tests/builtins/run.ts [--debug] [--keep] [case…]
 */
import { mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { basename, join, resolve } from "node:path";
import NodeErrors from "../../../jsc/bindings/ErrorCode.ts";

const here = import.meta.dirname;
const quickjs = resolve(here, "../..");
const root = resolve(quickjs, "../..");
const flags = process.argv.slice(2).filter(argument => argument.startsWith("--"));
const wanted = process.argv.slice(2).filter(argument => !argument.startsWith("--"));
const out = mkdtempSync(join(tmpdir(), "builtins-"));
const at = (...parts: string[]) => join(out, ...parts);
const limited = Bun.which("limited");

async function run(command: string[], slot = "free") {
  const program = Bun.spawn(limited ? [limited, slot, ...command] : command, {
    cwd: root,
    env: { ...process.env, NO_COLOR: "1" },
    stdout: "pipe",
    stderr: "pipe",
    timeout: 120_000,
  });
  const [stdout, stderr, status] = await Promise.all([
    new Response(program.stdout).text(),
    new Response(program.stderr).text(),
    program.exited,
  ]);
  return { status, stdout, stderr };
}

async function must(command: string[], slot?: string): Promise<string> {
  const { status, stdout, stderr } = await run(command, slot);
  if (status !== 0) throw new Error(`${command.join(" ")} ended with ${status}\n${stdout}${stderr}`);
  return stdout;
}

/** The tables and texts, and what stands in for the native code that they name. */
async function generate(): Promise<void> {
  await must([
    process.execPath,
    "src/codegen/bundle-modules.ts",
    "--engine=quickjs",
    "--platform=linux",
    "--arch=x64",
    `--codegen-path=${at("codegen")}`,
    `--types-path=${at("types")}`,
    `--modules-path=${at("js")}`,
    ...flags.filter(flag => flag === "--debug"),
  ]);
  const natives = readFileSync(at("codegen", "lokma_builtin_natives.c"), "utf8");
  const header = readFileSync(join(quickjs, "builtins.h"), "utf8");
  const declared = natives.matchAll(/^LkValue (\w+)\(JSContext \*ctx(, LkCallFrame \*frame)?\);$/gm);
  const symbols = new Map([...declared].map(([, symbol, frame]) => [symbol!, frame ? "FUNCTION" : "VALUE"]));
  for (const [, symbol] of header.matchAll(/^ +X\(\w+, \d+, (\w+)\)/gm)) symbols.set(symbol!, "FUNCTION");
  for (const symbol of symbols.keys()) if (header.includes(`LkValue ${symbol}(`)) symbols.delete(symbol);
  mkdirSync(at("include"));
  writeFileSync(at("include", "standins.inc"), [...symbols].map(([name, kind]) => `${kind}(${name})\n`).join(""));

  const errorCodes = NodeErrors.flatMap(([code, constructor, _name, ...others]) =>
    [constructor, ...others.filter(other => other != null)].map(({ name }) => [code, name]),
  );
  const standins = readFileSync(join(here, "standins.js"), "utf8");
  writeFileSync(at("standins.js"), `globalThis.errorCodes = ${JSON.stringify(errorCodes)};\n${standins}`);
}

/** Two programs that differ in their table of built-ins only: the texts, and what builtins/compile.c makes of them. */
async function compile(): Promise<Record<"text" | "bytecode", string>> {
  const common = ["-std=gnu17", "-D_GNU_SOURCE", "-DLOKMA_WASM", "-funsigned-char", "-O0", "-g1", "-w", "-fsanitize=address"];
  const objectOf = async (source: string) => {
    const object = at(`${basename(source, ".c")}.o`);
    await must(["clang", ...common, "-I", at("include"), "-I", quickjs, "-c", source, "-o", object]);
    return object;
  };
  const link = async (name: string, objects: string[]) => {
    const program = at(name);
    await must(["clang", "-fsanitize=address", ...objects, "-lm", "-lpthread", "-o", program]);
    return program;
  };
  const parts = ["libregexp.c", "libunicode.c", "dtoa.c"].map(file => join(quickjs, "engine", file));
  const [modules, compiler, texts, ...shared] = await Promise.all(
    [
      join(here, "modules.c"),
      join(quickjs, "builtins", "compile.c"),
      at("codegen", "lokma_builtin_texts.c"),
      at("codegen", "lokma_builtin_natives.c"),
      ...parts,
    ].map(objectOf),
  );
  const [, ...libraries] = shared;
  await must([await link("compile", [compiler!, texts!, ...libraries]), at("codegen", "lokma_builtin_bytecode.c")], "run");
  const bytecode = await objectOf(at("codegen", "lokma_builtin_bytecode.c"));
  return {
    text: await link("modules", [modules!, texts!, ...shared]),
    bytecode: await link("modules-bytecode", [modules!, bytecode, ...shared]),
  };
}

function differences(expected: string, actual: string): string[] {
  const [left, right] = [expected.split("\n"), actual.split("\n")];
  const lines = Array.from({ length: Math.max(left.length, right.length) }, (_, i) => i);
  return lines
    .filter(i => left[i] !== right[i])
    .map(i => `  line ${i + 1}\n    bun     ${left[i] ?? "(nothing)"}\n    quickjs ${right[i] ?? "(nothing)"}`);
}

/** Whether the file prints the same in both engines. */
async function compare(program: string, table: string, name: string): Promise<boolean> {
  const file = join(here, "cases", `${name}.js`);
  const [expected, { status, stdout, stderr }] = await Promise.all([
    must([process.execPath, join(here, "stock.js"), out, file]),
    run([program, at("standins.js"), file], "run"),
  ]);
  const different = differences(expected, stdout);
  const isFine = status === 0 && different.length === 0;
  const lines = expected.split("\n").length - 1;
  console.log(`${isFine ? "ok   " : "FAIL "} ${name} (${table}): ${lines} lines, ${different.length} differ`);
  if (!isFine) console.log(`${different.slice(0, 60).join("\n")}\n${stderr.slice(0, 4000)}`);
  return isFine;
}

let isFine = true;
try {
  await generate();
  const programs = await compile();
  for (const [table, program] of Object.entries(programs)) console.log(`${table}: ${(await must([program], "run")).trim()}`);
  const cases = readdirSync(join(here, "cases")).map(file => basename(file, ".js"));
  const unknown = wanted.filter(name => !cases.includes(name));
  if (unknown.length > 0) throw new Error(`there is no case ${unknown.join(", ")}: ${cases.sort().join(", ")}`);
  const chosen = cases.filter(name => wanted.length === 0 || wanted.includes(name)).sort();
  const results = await Promise.all(
    Object.entries(programs).flatMap(([table, program]) => chosen.map(name => compare(program, table, name))),
  );
  isFine = results.every(Boolean);
} catch (error) {
  console.error((error as Error).message);
  isFine = false;
} finally {
  if (flags.includes("--keep")) console.log(out);
  else rmSync(out, { recursive: true });
}
process.exit(isFine ? 0 : 1);

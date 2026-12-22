import { spawn, spawnSync } from "node:child_process";
import { existsSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { basename, join, resolve } from "node:path";
import { assert, BuildError } from "./error.ts";
import { writeIfChanged } from "./fs.ts";

export const missingFunctionsFile = "missing-functions.tsv";

interface Missing {
  symbol: string;
  referencedBy: string;
}

const usage = `usage: bun scripts/build/engine-stubs.ts count [--build-dir=<dir>]
       bun scripts/build/engine-stubs.ts list [--build-dir=<dir>] [--units=<inventory/units>] [--unit=<name>]`;

export function parseUndefinedSymbols(output: string): Missing[] {
  const missing: Missing[] = [];
  for (const line of output.split("\n")) {
    const symbol = /\bundefined symbol: (\S.*)$/.exec(line)?.[1];
    if (symbol !== undefined) {
      missing.push({ symbol, referencedBy: "" });
      continue;
    }
    const last = missing.at(-1);
    if (last !== undefined && last.referencedBy === "") {
      const place = /^>>> (?:referenced by )?(?:\S+:\()?(.+?)\)?$/.exec(line)?.[1];
      if (place !== undefined) last.referencedBy = place;
    }
  }
  return missing.sort((a, b) => (a.symbol < b.symbol ? -1 : a.symbol > b.symbol ? 1 : 0));
}

export function stubSource(symbols: readonly string[]): string {
  return [
    "#include <stdlib.h>",
    "#include <string.h>",
    "#include <unistd.h>",
    "",
    "__attribute__((noreturn, cold)) static void lokma_missing(const char *name)",
    "{",
    '    static const char prefix[] = "error: this function has no counterpart on quickjs-ng yet: ";',
    "    (void)!write(STDERR_FILENO, prefix, sizeof(prefix) - 1);",
    "    (void)!write(STDERR_FILENO, name, strlen(name));",
    '    (void)!write(STDERR_FILENO, "\\n", 1);',
    "    abort();",
    "}",
    "",
    ...symbols.flatMap((symbol, index) => {
      const name = JSON.stringify(symbol);
      return [
        `void lokma_stub_${index}(void) __asm__(${name});`,
        `__attribute__((weak, noreturn)) void lokma_stub_${index}(void) { lokma_missing(${name}); }`,
      ];
    }),
    "",
  ].join("\n");
}

export interface Compilation {
  command: string;
  units: string[];
}

export interface StubInputs {
  rust: string[];
  cxx: string[];
  c: Compilation[];
}

export function staticsOfRust(text: string): string[] {
  const patterns = [
    /\bstatic\s+(?:mut\s+)?([A-Za-z_]\w*)\s*:/g,
    /#\[(?:unsafe\()?link_name\s*=\s*"([^"]+)"\)?\]\s*(?:pub(?:\([^)]*\))?\s+)?(?:safe\s+|unsafe\s+)?static\b/g,
  ];
  return patterns.flatMap(pattern => [...text.matchAll(pattern)].map(([, name]) => name!));
}

export function variablesOfCxx(text: string): string[] {
  const declared = /^\s*extern\s+(?:"C"\s+)?[^(){};=]*?\b([A-Za-z_]\w*)\s*(?:\[[^\]]*\]\s*)*;/gm;
  return [...text.matchAll(declared)].map(([, name]) => name!);
}

export function variablesOfModule(assembly: string): string[] {
  const external = /^@(?:"([^"]+)"|([\w.$]+)) = (?:external|extern_weak)\b/gm;
  return [...assembly.matchAll(external)].map(([, quoted, plain]) => quoted ?? plain!);
}

function run(
  command: string,
  args: string[],
  shell: boolean,
): Promise<{ status: number | null; out: string; err: string }> {
  return new Promise((done, failed) => {
    const child = spawn(command, args, { shell, stdio: ["ignore", "pipe", "pipe"] });
    const out: Buffer[] = [];
    const err: Buffer[] = [];
    child.stdout.on("data", chunk => out.push(chunk));
    child.stderr.on("data", chunk => err.push(chunk));
    child.on("error", failed);
    child.on("close", status =>
      done({ status, out: Buffer.concat(out).toString(), err: Buffer.concat(err).toString() }),
    );
  });
}

async function findVariables({ rust, cxx, c }: StubInputs, symbols: readonly string[]): Promise<string[]> {
  const wanted = new Set(symbols);
  const found = new Set<string>();
  const add = (names: string[]) => names.filter(name => wanted.has(name)).forEach(name => found.add(name));
  for (const path of rust) add(staticsOfRust(readFileSync(path, "utf8")));
  for (const path of cxx) add(variablesOfCxx(readFileSync(path, "utf8")));
  const waiting = c.flatMap(({ command, units }) =>
    units.map(unit => `${command} -w -g0 -S -emit-llvm -Xclang -disable-llvm-passes -o - ${unit}`),
  );
  const work = async () => {
    for (let command = waiting.pop(); command !== undefined; command = waiting.pop()) {
      const { status, out, err } = await run(command, [], true);
      if (status !== 0) throw new BuildError(`could not read what a unit declares:\n${err}`);
      add(variablesOfModule(out));
    }
  };
  await Promise.all(Array.from({ length: 4 }, work));
  return [...found].sort();
}

async function generate(args: string[]): Promise<void> {
  const separator = args.indexOf("--");
  const [source, report, probe, inputs] = args.slice(0, separator);
  const [linker, ...linkArgs] = args.slice(separator + 1);
  assert(separator === 4 && linker !== undefined, usage);
  const linked = spawnSync(linker, [...linkArgs, "-o", probe!], { encoding: "utf8", maxBuffer: 1 << 28 });
  rmSync(probe!, { force: true });
  if (linked.error) throw new BuildError(`could not run ${linker}`, { cause: linked.error });
  if (linked.status !== 0) {
    const errors = linked.stderr.split("\n").filter(line => /error|undefined version|duplicate/.test(line));
    throw new BuildError(`the link that looks for missing functions failed:\n${errors.slice(0, 40).join("\n")}`);
  }
  const missing = parseUndefinedSymbols(linked.stderr);
  const symbols = missing.map(({ symbol }) => symbol);
  const variables = await findVariables(JSON.parse(readFileSync(inputs!, "utf8")), symbols);
  if (variables.length > 0) {
    throw new BuildError(
      `variables have no definition, and a stub can only stand in for a function: ${variables.join(", ")}`,
    );
  }
  writeIfChanged(source!, stubSource(symbols));
  writeIfChanged(report!, missing.map(({ symbol, referencedBy }) => `${symbol}\t${referencedBy}\n`).join(""));
  console.log(`${missing.length} functions have no counterpart on quickjs-ng yet`);
}

function option(args: string[], name: string): string | undefined {
  return args.find(arg => arg.startsWith(`--${name}=`))?.slice(name.length + 3);
}

function readMissing(args: string[]): Missing[] {
  const directory = option(args, "build-dir") ?? resolve(import.meta.dirname, "..", "..", "build", "debug-quickjs");
  const file = resolve(directory, missingFunctionsFile);
  assert(existsSync(file), `${file} does not exist`, { hint: "It is written by a build with --engine=quickjs" });
  return readFileSync(file, "utf8")
    .split("\n")
    .filter(Boolean)
    .map(line => {
      const [symbol, referencedBy] = line.split("\t");
      return { symbol: symbol!, referencedBy: referencedBy ?? "" };
    });
}

function unitsOfSymbols(directory: string): Map<string, string> {
  const units = new Map<string, string>();
  for (const file of readdirSync(directory).filter(name => name.endsWith(".tsv"))) {
    for (const line of readFileSync(join(directory, file), "utf8").split("\n")) {
      const [kind, name] = line.split("\t");
      if (kind === "symbol") units.set(name!, basename(file, ".tsv"));
    }
  }
  return units;
}

const unitsByPrefix: readonly (readonly [prefix: string, unit: string])[] = [
  ["Bun__Bindgen__", "bindgen"],
  ["_ZN2v8", "v8-api"],
  ["_ZNK2v8", "v8-api"],
  ["_ZN4node", "v8-api"],
  ["_ZN3uWS", "http"],
  ["simdutf__", "services"],
  ["Bun__AOT__", "(goes with the ahead-of-time compiler)"],
  ["bun_aot_interface.", "(goes with the ahead-of-time compiler)"],
];

function unitOf(symbol: string, units: ReadonlyMap<string, string>): string {
  return units.get(symbol) ?? unitsByPrefix.find(([prefix]) => symbol.startsWith(prefix))?.[1] ?? "(no unit)";
}

function list(args: string[]): void {
  const inventory = process.env.LOKMA === undefined ? undefined : join(process.env.LOKMA, "inventory", "units");
  const directory = option(args, "units") ?? inventory;
  if (directory === undefined) {
    console.error(
      "No work lists: only names with a known prefix get a unit. Pass --units=<the folder inventory/units>",
    );
  } else {
    assert(existsSync(directory), `${directory} does not exist`, { hint: "Pass --units=<the folder inventory/units>" });
  }
  const units = directory === undefined ? new Map<string, string>() : unitsOfSymbols(directory);
  const byUnit = Map.groupBy(readMissing(args), ({ symbol }) => unitOf(symbol, units));
  const only = option(args, "unit");
  const shown = [...byUnit]
    .filter(([unit]) => only === undefined || unit === only)
    .sort(([a, inA], [b, inB]) => inB.length - inA.length || a.localeCompare(b));
  for (const [unit, missing] of shown) {
    console.log(`${unit}: ${missing.length}`);
    for (const { symbol, referencedBy } of missing) console.log(`  ${symbol}\t${referencedBy}`);
  }
}

if (import.meta.main) {
  try {
    const [command, ...args] = process.argv.slice(2);
    if (command === "generate") await generate(args);
    else if (command === "count") console.log(readMissing(args).length);
    else if (command === "list") list(args);
    else throw new BuildError(usage);
  } catch (error) {
    if (!(error instanceof BuildError)) throw error;
    process.stderr.write(error.format());
    process.exit(1);
  }
}

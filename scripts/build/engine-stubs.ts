import { spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, readdirSync, readFileSync, statSync } from "node:fs";
import { basename, dirname, join, resolve } from "node:path";
import { assert, BuildError } from "./error.ts";
import { writeIfChanged } from "./fs.ts";
import { quote } from "./shell.ts";

export const missingFunctionsFile = "missing-functions.tsv";
const declarationsFile = "engine-declarations.json";

/** With `true` a build fails when a function has no counterpart, instead of giving it a stub that ends the program. */
const missingFunctionIsAnError: boolean = false;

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

function nameInSource(symbol: string, machO: boolean): string {
  return machO ? symbol.replace(/^_/, "") : symbol;
}

export function stubSource(symbols: readonly string[], machO = false): string {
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
      const name = JSON.stringify(nameInSource(symbol, machO));
      return [
        `void lokma_stub_${index}(void) __asm__(${JSON.stringify(symbol)});`,
        `__attribute__((weak, noreturn)) void lokma_stub_${index}(void) { lokma_missing(${name}); }`,
      ];
    }),
    "",
  ].join("\n");
}

export interface Unit {
  source: string;
  object: string;
}

export interface Compilation {
  command: string;
  units: Unit[];
}

export interface StubInputs {
  /** The symbols of the link begin with an underscore that the names in the sources do not have. */
  machO: boolean;
  rust: string[];
  compilations: Compilation[];
}

export function staticsOfRust(text: string): string[] {
  const patterns = [
    /\bstatic\s+(?:mut\s+)?([A-Za-z_]\w*)\s*:/g,
    /#\[(?:unsafe\()?link_name\s*=\s*"([^"]+)"\)?\]\s*(?:pub(?:\([^)]*\))?\s+)?(?:safe\s+|unsafe\s+)?static\b/g,
  ];
  return patterns.flatMap(pattern => [...text.matchAll(pattern)].map(([, name]) => name!));
}

export function variablesOfModule(assembly: string): string[] {
  const external = /^@(?:"([^"]+)"|([\w.$]+)) = (?:external|extern_weak)\b/gm;
  return [...assembly.matchAll(external)].map(([, quoted, plain]) => quoted?.replace(/^\\01/, "") ?? plain!);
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

interface Declaration {
  stamp: string;
  variables: string[];
}

function readDeclarations(file: string): Record<string, Declaration> {
  try {
    return JSON.parse(readFileSync(file, "utf8"));
  } catch {
    return {};
  }
}

function hashOf(...parts: string[]): string {
  return createHash("sha256").update(parts.join("\0")).digest("hex");
}

async function variablesOfUnits(compilations: Compilation[], cacheFile: string): Promise<string[]> {
  const known = readDeclarations(cacheFile);
  const declarations: Record<string, Declaration> = {};
  const script = readFileSync(import.meta.filename, "utf8");
  const windows = process.platform === "win32";
  const waiting = compilations.flatMap(({ command, units }) => {
    const compilation = hashOf(script, command);
    return units.flatMap(({ source, object }) => {
      const { mtimeNs, size } = statSync(object, { bigint: true });
      const stamp = hashOf(compilation, source, `${mtimeNs}:${size}`);
      if (known[object]?.stamp === stamp) {
        declarations[object] = known[object];
        return [];
      }
      const ask = `${command} -w -g0 -S -emit-llvm -Xclang -disable-llvm-passes -o - ${quote(source, windows)}`;
      return [{ object, stamp, ask }];
    });
  });
  const work = async () => {
    for (let unit = waiting.pop(); unit !== undefined; unit = waiting.pop()) {
      const { status, out, err } = await run(unit.ask, [], true);
      if (status !== 0) throw new BuildError(`could not read what a unit declares:\n${err}`);
      declarations[unit.object] = { stamp: unit.stamp, variables: variablesOfModule(out) };
    }
  };
  await Promise.all(Array.from({ length: 4 }, work));
  writeIfChanged(cacheFile, JSON.stringify(declarations));
  return Object.values(declarations).flatMap(({ variables }) => variables);
}

async function generate(args: string[]): Promise<void> {
  const separator = args.indexOf("--");
  const [source, report, inputs] = args.slice(0, separator);
  const [linker, ...linkArgs] = args.slice(separator + 1);
  assert(separator === 3 && linker !== undefined, usage);
  const { machO, rust, compilations }: StubInputs = JSON.parse(readFileSync(inputs!, "utf8"));
  const link = run(linker, [...linkArgs, "-o", "/dev/null"], false).catch(cause => {
    throw new BuildError(`could not run ${linker}`, { cause });
  });
  const declared = variablesOfUnits(compilations, resolve(dirname(report!), declarationsFile));
  await Promise.allSettled([link, declared]);
  const linked = await link;
  const declaredByUnits = await declared;
  if (linked.status !== 0) {
    const errors = linked.err.split("\n").filter(line => /error|undefined version|duplicate/.test(line));
    throw new BuildError(`the link that looks for missing functions failed:\n${errors.slice(0, 40).join("\n")}`);
  }
  const missing = parseUndefinedSymbols(linked.err);
  const symbols = missing.map(({ symbol }) => symbol);
  const variables = new Set([...declaredByUnits, ...rust.flatMap(path => staticsOfRust(readFileSync(path, "utf8")))]);
  const refused = symbols.filter(symbol => variables.has(nameInSource(symbol, machO)));
  if (refused.length > 0) {
    throw new BuildError(
      `variables have no definition, and a stub can only stand in for a function: ${refused.join(", ")}`,
    );
  }
  writeIfChanged(source!, stubSource(symbols, machO));
  writeIfChanged(report!, missing.map(({ symbol, referencedBy }) => `${symbol}\t${referencedBy}\n`).join(""));
  console.log(`${missing.length} functions have no counterpart on quickjs-ng yet`);
  if (missingFunctionIsAnError && missing.length > 0) {
    throw new BuildError(`functions without a counterpart, listed in ${report}: ${symbols.join(", ")}`);
  }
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

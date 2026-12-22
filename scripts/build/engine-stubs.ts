import { spawnSync } from "node:child_process";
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

function staticsDeclaredIn(sources: readonly string[], symbols: readonly string[]): string[] {
  const wanted = new Set(symbols);
  const found = new Set<string>();
  for (const source of sources) {
    const text = readFileSync(source, "utf8");
    for (const [, name] of text.matchAll(/\bstatic\s+(?:mut\s+)?([A-Za-z_]\w*)\s*:/g)) {
      if (wanted.has(name!)) found.add(name!);
    }
  }
  return [...found].sort();
}

function generate(args: string[]): void {
  const separator = args.indexOf("--");
  const [source, report, probe, rustSources] = args.slice(0, separator);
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
  const statics = staticsDeclaredIn(readFileSync(rustSources!, "utf8").split("\n").filter(Boolean), symbols);
  if (statics.length > 0) {
    throw new BuildError(
      `variables have no definition, and a stub can only stand in for a function: ${statics.join(", ")}`,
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
  const directory =
    option(args, "units") ?? join(process.env.LOKMA ?? "/home/libir/Desktop/lokma", "inventory", "units");
  assert(existsSync(directory), `${directory} does not exist`, { hint: "Pass --units=<the folder inventory/units>" });
  const units = unitsOfSymbols(directory);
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
    if (command === "generate") generate(args);
    else if (command === "count") console.log(readMissing(args).length);
    else if (command === "list") list(args);
    else throw new BuildError(usage);
  } catch (error) {
    if (!(error instanceof BuildError)) throw error;
    process.stderr.write(error.format());
    process.exit(1);
  }
}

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

const declarationsOfVariables = {
  rust: [
    /\bstatic\s+(?:mut\s+)?([A-Za-z_]\w*)\s*:/g,
    /#\[(?:unsafe\()?link_name\s*=\s*"([^"]+)"\)?\]\s*(?:pub(?:\([^)]*\))?\s+)?(?:safe\s+|unsafe\s+)?static\b/g,
  ],
  c: [/^\s*extern\s+(?:"C"\s+)?[^(){};=]*?\b([A-Za-z_]\w*)\s*(?:\[[^\]]*\]\s*)*;/gm],
};

export function variablesDeclaredIn(text: string, language: keyof typeof declarationsOfVariables): string[] {
  return declarationsOfVariables[language].flatMap(pattern => [...text.matchAll(pattern)].map(([, name]) => name!));
}

export function namesInC(text: string): { used: Set<string>; called: Set<string> } {
  const code = text.replace(/\/\*[\s\S]*?\*\/|\/\/.*|"(?:\\.|[^"\\\n])*"/g, " ");
  const used = new Set<string>();
  const called = new Set<string>();
  for (const [, name, call] of code.matchAll(/\b([A-Za-z_]\w*)\b(\s*\()?/g)) {
    used.add(name!);
    if (call !== undefined) called.add(name!);
  }
  return { used, called };
}

export function findVariables(
  sources: Iterable<{ text: string; language: "rust" | "c" }>,
  symbols: readonly string[],
): string[] {
  const variables = new Set<string>();
  const usedInC = new Set<string>();
  const functionsInC = new Set<string>();
  for (const { text, language } of sources) {
    for (const name of variablesDeclaredIn(text, language)) variables.add(name);
    if (language === "rust") continue;
    const { used, called } = namesInC(text);
    for (const name of used) usedInC.add(name);
    for (const name of called) functionsInC.add(name);
  }
  return symbols.filter(name => variables.has(name) || (usedInC.has(name) && !functionsInC.has(name))).sort();
}

function* readSources(list: string): Generator<{ text: string; language: "rust" | "c" }> {
  for (const path of readFileSync(list, "utf8").split("\n").filter(Boolean)) {
    yield { text: readFileSync(path, "utf8"), language: path.endsWith(".rs") ? "rust" : "c" };
  }
}

function generate(args: string[]): void {
  const separator = args.indexOf("--");
  const [source, report, probe, sources] = args.slice(0, separator);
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
  const variables = findVariables(readSources(sources!), symbols);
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

/// Which files of `jsc/` a build compiles, for which processor and how. By name, so that a new file needs no line in a list.
///
///     jsc-files.ts <x64|arm64> [program|tests]     a line for each file: path, tier, flags
///
/// | | |
/// |---|---|
/// | `jsc/borders/` | headers, and stand-ins for tests |
/// | `jsc/engine.c` | the one unit that `core.c` includes |
/// | `jsc/core/`, `jsc/doors/`, `jsc/runtime/JSAPI….c` | the shared half on the new core: `jsc/engine.c` includes them, in one unit with it |
/// | `jsc/bytecompiler/` | reads the parser's own structs, so it is compiled in one unit with the parser |
/// | `X86…`, `MacroAssemblerX86…` | x64 only |
/// | `ARM64…`, `MacroAssemblerARM64…` | arm64 only |
/// | `…Dump…`, `…Validate…` | only in builds for tests: a program that calls one does not link |
/// | `jit/`, `assembler/`, `yarr/`; `dfg/`, `wtf/graph/`; `b3/`, `ftl/` | only with the tier `LOKMA_JIT`, `LOKMA_DFG`, `LOKMA_FTL` |
import { readdirSync } from "node:fs";
import { basename, join, resolve } from "node:path";

export type Processor = "x64" | "arm64";
export type Tier = "" | "LOKMA_JIT" | "LOKMA_DFG" | "LOKMA_FTL";

export interface JscFile {
  /** From `src/quickjs`. */
  path: string;
  tier: Tier;
  cflags: string[];
}

const tiers: [string, Tier][] = [
  ["jsc/b3/", "LOKMA_FTL"],
  ["jsc/ftl/", "LOKMA_FTL"],
  ["jsc/dfg/", "LOKMA_DFG"],
  ["jsc/wtf/graph/", "LOKMA_DFG"],
  ["jsc/jit/", "LOKMA_JIT"],
  ["jsc/assembler/", "LOKMA_JIT"],
  ["jsc/yarr/", "LOKMA_JIT"],
];

const processors: [RegExp, Processor][] = [
  [/^(MacroAssembler)?X86/, "x64"],
  [/^(MacroAssembler)?ARM64/, "arm64"],
];

/** From `src/quickjs`: a file names a header of its neighbours without their folder. */
export const includes = ["jsc/borders", ".", "engine", "jsc/runtime", "jsc/heap", "jsc/bytecode", "jsc/interpreter", "jsc/llint", "jsc", "jsc/jit", "jsc/assembler", "jsc/dfg", "jsc/wtf/graph", "jsc/ftl", "jsc/b3", "jsc/b3/air"];

const inTheUnit = /^jsc\/(bytecompiler|core|doors)\/|^jsc\/runtime\/JSAPI\w*\.c$/;
const onlyInTests = /(Dump|Dumper|DumpEffects|Validate|ValidateUnlinked)\.c$/;

/** The frame of the interpreter: `docs/lokma-jit/trial-T3.md`. Four registers belong to it on x64, no compiler may take them. */
const interpreter = ["-O2", "-fomit-frame-pointer", "-fno-vectorize", "-fno-slp-vectorize", "-fno-unroll-loops", "-fno-stack-protector", "-ffunction-sections"];
const fixed = ["-ffixed-r12", "-ffixed-r13", "-ffixed-r14", "-ffixed-r15"];

/** Functions that the interpreter and machine code call with the frame's registers in use. */
const calledByTheFrame = /\/(CommonSlowPaths|JITOperations|JITPropertyAccess|DFGOperations|FTLOperations)\w*\.c$/;
/** A compile leaves from any depth through DFGGate.h where a node or a phase is not written yet. */
const compiler = /^jsc\/(dfg|wtf\/graph|ftl|b3)[/]/;

function flagsOf(path: string, processor: Processor): string[] {
  if (!path.startsWith("jsc/llint/")) return ["-Os", ...(processor === "x64" && calledByTheFrame.test(path) ? fixed : []), ...(compiler.test(path) ? ["-include", "jsc/dfg/DFGGate.h"] : [])];
  const isFrame = path === "jsc/llint/LLIntStubs.c" || path.startsWith("jsc/llint/LowLevelInterpreter");
  return [...(isFrame ? interpreter : ["-Os"]), ...(processor === "x64" ? fixed : [])];
}

export function jscFiles(quickjs: string, processor: Processor, forTests: boolean): JscFile[] {
  return readdirSync(join(quickjs, "jsc"), { recursive: true, withFileTypes: true })
    .filter(entry => entry.isFile() && entry.name.endsWith(".c"))
    .map(entry => join(entry.parentPath, entry.name).slice(quickjs.length + 1).replaceAll("\\", "/"))
    .filter(path => !path.startsWith("jsc/borders/") && !inTheUnit.test(path) && path !== "jsc/engine.c" && basename(path) !== "generateYarrTables.c")
    .filter(path => processors.every(([name, only]) => only === processor || !name.test(basename(path))))
    .filter(path => forTests || !onlyInTests.test(path))
    .sort()
    .map(path => ({ path, tier: tiers.find(([folder]) => path.startsWith(folder))?.[1] ?? "", cflags: flagsOf(path, processor) }));
}

if (import.meta.main) {
  const [processor, what = "program"] = process.argv.slice(2);
  if ((processor !== "x64" && processor !== "arm64") || (what !== "program" && what !== "tests")) throw new Error("usage: jsc-files.ts <x64|arm64> [program|tests]");
  for (const { path, tier, cflags } of jscFiles(resolve(import.meta.dirname, ".."), processor, what === "tests")) console.log([path, tier || "-", cflags.join(" ")].join("\t"));
}

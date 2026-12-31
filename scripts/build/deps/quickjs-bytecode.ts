import { readdirSync } from "node:fs";
import { basename, resolve } from "node:path";
import type { CodegenFields, Config } from "../config.ts";
import { depBuildDir, type GenStep } from "../source.ts";
import { toolIdentityFile } from "../tools.ts";

const keepsTexts = process.env.LOKMA_BUILTIN_TEXTS === "1";

const texts = "lokma_builtin_texts.c";

/**
 * The C file that a build compiles where bundle-modules.ts wrote `source`: for the table of texts, the table of bytecode
 * that `bytecodeSteps` makes of it. LOKMA_BUILTIN_TEXTS=1 keeps the texts.
 */
export function builtinTable(cfg: Pick<CodegenFields, "codegenDir">, source: string): string {
  return keepsTexts || basename(source) !== texts ? source : resolve(cfg.codegenDir, "lokma_builtin_bytecode.c");
}

/**
 * Compiles src/quickjs/builtins/compile.c with the engine for the machine that builds, and runs it over the table of
 * texts. The engine refuses bytecode of another `BC_VERSION` but cannot see a changed meaning, so every file of the engine
 * is an input.
 */
export function bytecodeSteps(cfg: Config): GenStep[] {
  if (keepsTexts) return [];
  const directory = resolve(cfg.cwd, "src", "quickjs");
  const engine = resolve(directory, "engine");
  const engineFiles = readdirSync(engine, { recursive: true, encoding: "utf8" })
    .filter(name => name.endsWith(".c") || name.endsWith(".h"))
    .sort()
    .map(name => resolve(engine, name));
  const header = resolve(directory, "builtins.h");
  const source = resolve(directory, "builtins", "compile.c");
  const shared = resolve(directory, "builtins", "bytecode.h");
  const table = resolve(cfg.codegenDir, texts);
  const object = resolve(depBuildDir(cfg, "quickjs"), "compile-builtins.o");
  const tool = resolve(depBuildDir(cfg, "quickjs"), `compile-builtins${cfg.host.exeSuffix}`);
  const compiler = [cfg.hostCc, "-w", "-std=gnu17", "-D_GNU_SOURCE", "-funsigned-char"];
  const identity = toolIdentityFile(cfg, "hostCc");
  const parts = ["libregexp.c", "libunicode.c", "dtoa.c"].map(name => resolve(engine, name));
  return [
    {
      outputs: [object],
      inputs: [source, shared, header, identity, ...engineFiles],
      cmd: [...compiler, "-O1", "-r", "-nostdlib", source, ...parts, "-o", object],
      cwd: cfg.cwd,
      desc: "engine for the compiler of built-in modules",
    },
    {
      outputs: [tool],
      inputs: [object, table, header, identity],
      cmd: [...compiler, `-I${directory}`, object, table, "-lm", "-lpthread", "-o", tool],
      cwd: cfg.cwd,
      desc: "compiler of built-in modules",
    },
    {
      outputs: [builtinTable(cfg, table)],
      inputs: [tool],
      cmd: [tool, builtinTable(cfg, table)],
      cwd: cfg.cwd,
      desc: "built-in modules as bytecode",
    },
  ];
}

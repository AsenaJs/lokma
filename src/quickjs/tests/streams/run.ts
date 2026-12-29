/**
 * Tests the web streams of src/js/internal/webstreams in the engine of this tree:
 *
 * - `wpt`: the web platform tests of test/js/third_party/wpt-streams, as they are
 * - the files of `cases`: what they print is compared with the bun that runs this script
 * - the files of `own`: they check by themselves. A file of the same name in `preludes` runs before the classes of the
 *   streams are made
 *
 *     . "$LOKMA/tools/env.sh" && bun src/quickjs/tests/streams/run.ts [--debug] [--fast] [part of a name…]
 *
 * `--fast` compiles without the address sanitizer.
 */
import {
  copyFileSync,
  existsSync,
  lstatSync,
  mkdirSync,
  mkdtempSync,
  readdirSync,
  readFileSync,
  renameSync,
  rmSync,
  writeFileSync,
} from "node:fs";
import { tmpdir } from "node:os";
import { basename, dirname, join, relative, resolve } from "node:path";
import NodeErrors from "../../../jsc/bindings/ErrorCode.ts";

const here = import.meta.dirname;
const quickjs = resolve(here, "../..");
const root = resolve(quickjs, "../..");
const wpt = join(root, "test/js/third_party/wpt-streams");
const flags = process.argv.slice(2).filter(argument => argument.startsWith("--"));
const wanted = process.argv.slice(2).filter(argument => !argument.startsWith("--"));
const out = mkdtempSync(join(tmpdir(), "streams-"));
const at = (...parts: string[]) => join(out, ...parts);
const limited = Bun.which("limited");
const isWanted = (name: string) => wanted.length === 0 || wanted.some(part => name.includes(part));

async function run(slot: "free" | "run", command: string[]) {
  const program = Bun.spawn(limited ? [limited, slot, ...command] : command, {
    cwd: root,
    env: { ...process.env, NO_COLOR: "1" },
    stdout: "pipe",
    stderr: "pipe",
    timeout: 600_000,
  });
  const [stdout, stderr, status] = await Promise.all([
    new Response(program.stdout).text(),
    new Response(program.stderr).text(),
    program.exited,
  ]);
  return { status, stdout, stderr };
}

async function must(slot: "free" | "run", command: string[]): Promise<string> {
  const { status, stdout, stderr } = await run(slot, command);
  if (status !== 0) throw new Error(`${command.join(" ")} ended with ${status}\n${stdout}${stderr}`);
  return stdout;
}

/** The texts of src/js, and what stands in for the native code that they name, but for what the two units of the streams define. */
async function generate(): Promise<void> {
  await must("free", [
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
  const defined = ["glue/streams.c", "glue/streams_bun.c"]
    .map(file => readFileSync(join(quickjs, file), "utf8"))
    .join(header);
  const declared = natives.matchAll(/^LkValue (\w+)\(JSContext \*ctx(, LkCallFrame \*frame)?\);$/gm);
  const symbols = new Map([...declared].map(([, symbol, frame]) => [symbol!, frame ? "FUNCTION" : "VALUE"]));
  for (const [, symbol] of header.matchAll(/^ +X\(\w+, \d+, (\w+)\)/gm)) symbols.set(symbol!, "FUNCTION");
  for (const symbol of symbols.keys()) if (defined.includes(`LkValue ${symbol}(`)) symbols.delete(symbol);
  mkdirSync(at("include"));
  writeFileSync(at("include", "standins.inc"), [...symbols].map(([name, kind]) => `${kind}(${name})\n`).join(""));

  const errorCodes = NodeErrors.flatMap(([code, constructor, _name, ...others]) =>
    [constructor, ...others.filter(other => other != null)].map(({ name }) => [code, name]),
  );
  const standins = readFileSync(join(here, "../builtins/standins.js"), "utf8");
  writeFileSync(at("standins.js"), `globalThis.errorCodes = ${JSON.stringify(errorCodes)};\n${standins}`);
}

const sha = (...texts: (string | Uint8Array)[]) => {
  const hasher = new Bun.CryptoHasher("sha256");
  for (const text of texts) hasher.update(text);
  return hasher.digest("hex").slice(0, 32);
};

/** A folder that stays, in which only this user can put objects to link. */
function objectFolder(): string {
  const folder = join(tmpdir(), "streams-objects");
  mkdirSync(folder, { recursive: true, mode: 0o700 });
  const found = lstatSync(folder);
  if (!found.isDirectory() || found.uid !== process.getuid!() || found.mode & 0o022) {
    throw new Error(`${folder} has to be a directory of this user that nobody else can write to`);
  }
  return folder;
}

/** Compiles into a folder that stays. The engine takes a minute on a busy machine and rarely changes. */
async function compile(): Promise<string> {
  const engine = ["libregexp.c", "libunicode.c", "dtoa.c"].map(file => join(quickjs, "engine", file));
  const sources = [
    join(here, "program.c"),
    ...["lokma_builtin_texts.c", "lokma_builtin_natives.c"].map(file => at("codegen", file)),
    ...engine,
  ];
  const mode = flags.includes("--fast") ? ["-O2"] : ["-O0", "-g1", "-fsanitize=address"];
  const common = ["-std=gnu17", "-D_GNU_SOURCE", "-DLOKMA_WASM", "-funsigned-char", "-w", ...mode];
  const cache = objectFolder();
  const included = [".", "engine", "glue", "tests", "tests/streams"].flatMap(folder =>
    readdirSync(join(quickjs, folder))
      .filter(file => /\.[ch]$/.test(file))
      .map(file => join(quickjs, folder, file)),
  );
  const ofEngine = sha(...included.sort().map(file => readFileSync(file)));
  const standins = readFileSync(at("include", "standins.inc"));
  const objects = await Promise.all(
    sources.map(async source => {
      const key = sha(readFileSync(source), ofEngine, standins, common.join(" "));
      const object = join(cache, `${basename(source, ".c")}-${key}.o`);
      if (existsSync(object)) return object;
      const unfinished = at(`${basename(source, ".c")}.o`);
      await must("free", ["clang", ...common, "-I", at("include"), "-I", quickjs, "-c", source, "-o", unfinished]);
      copyFileSync(unfinished, `${object}.${process.pid}`);
      renameSync(`${object}.${process.pid}`, object);
      return object;
    }),
  );
  await must("free", ["clang", ...mode, ...objects, "-lm", "-lpthread", "-o", at("program")]);
  return at("program");
}

/** The sources of a web platform test, its `// META: script=` files first. */
function withIncludes(file: string): string {
  const source = readFileSync(file, "utf8");
  const includes = [...source.matchAll(/^\/\/ META: script=(.*)$/gm)].map(([, written]) => {
    const name = written!.trim().replace("/resources/WebIDLParser.js", "/resources/webidl2/lib/webidl2.js");
    return readFileSync(name.startsWith("/") ? join(wpt, name) : join(dirname(file), name), "utf8");
  });
  return [...includes, source].join("\n;\n");
}

const wptTests = () => [...new Bun.Glob("streams/**/*.any.js").scanSync(wpt)];

/** One program for each folder of tests, so that they run side by side. */
async function bundleWpt(): Promise<{ name: string; file: string }[]> {
  const files = wptTests().filter(isWanted).sort();
  if (files.length === 0) return [];
  const built = await Bun.build({ entrypoints: [join(here, "wpt.ts")], target: "browser", format: "iife" });
  const runner = await built.outputs[0]!.text();
  const idlFiles = Object.fromEntries(
    ["streams", "dom"].map(name => [name, readFileSync(join(wpt, "interfaces", `${name}.idl`), "utf8")]),
  );
  const groups = Map.groupBy(files, file => file.split("/").slice(1, -1)[0] ?? "general");
  return [...groups].map(([group, members]) => {
    const wptFiles = Object.fromEntries(members.map(file => [file, withIncludes(join(wpt, file))]));
    const file = at(`wpt-${group}.js`);
    const data = Object.entries({ wptFiles, idlFiles });
    writeFileSync(
      file,
      data.map(([key, value]) => `globalThis.${key} = ${JSON.stringify(value)};\n`).join("") + runner,
    );
    return { name: `wpt ${group}`, file };
  });
}

function differences(expected: string, actual: string): string[] {
  const left = expected.split("\n");
  const right = actual.split("\n");
  return Array.from({ length: Math.max(left.length, right.length) }, (_, i) => i)
    .filter(i => left[i] !== right[i])
    .map(i => `  line ${i + 1}\n    bun     ${left[i] ?? "(nothing)"}\n    quickjs ${right[i] ?? "(nothing)"}`);
}

const testsOf = (folder: string) => readdirSync(join(here, folder)).map(file => `${folder}/${file}`);
const filesOf = (folder: string) =>
  testsOf(folder)
    .filter(isWanted)
    .map(test => join(here, test));

let isFine = true;
const report = (isGood: boolean, name: string, text: string) => {
  isFine &&= isGood;
  console.log(`${isGood ? "ok   " : "FAIL "} ${name}: ${text}`);
};

try {
  const tests = [...testsOf("cases"), ...testsOf("own"), ...wptTests()];
  const unmatched = wanted.filter(part => !tests.some(test => test.includes(part)));
  if (unmatched.length > 0) throw new Error(`FAIL  no test matches ${unmatched.join(", ")}`);
  await generate();
  const program = await compile();
  const inQuickjs = (file: string) => {
    const prelude = join(here, "preludes", basename(file));
    let world = join(here, "world.js");
    if (existsSync(prelude)) {
      const together = at(`world-${basename(file)}`);
      writeFileSync(together, readFileSync(world, "utf8") + readFileSync(prelude, "utf8"));
      world = together;
    }
    return run("run", [program, at("standins.js"), world, file]);
  };

  const compareCase = async (file: string) => {
    const [expected, { status, stdout, stderr }] = await Promise.all([
      must("run", [process.execPath, file]),
      inQuickjs(file),
    ]);
    const different = differences(expected, stdout);
    const isGood = status === 0 && different.length === 0;
    report(isGood, relative(here, file), `${expected.split("\n").length - 1} lines, ${different.length} differ`);
    if (!isGood) console.log(`${different.slice(0, 40).join("\n")}\n${stderr.slice(0, 3000)}`);
  };
  const runOwn = async (name: string, file: string, ending: RegExp) => {
    const { status, stdout, stderr } = await inQuickjs(file);
    const last = stdout.trim().split("\n").at(-1)!;
    const isEnded = ending.test(last);
    const isGood = status === 0 && !stdout.includes("FAIL") && isEnded;
    report(isGood, name, isEnded ? last : `did not come to its end ${last}`);
    if (!isGood) console.log(`${stdout.slice(0, 20_000)}${stderr.slice(0, 4000)}`);
  };
  await Promise.all([
    ...filesOf("cases").map(compareCase),
    ...filesOf("own").map(file => runOwn(relative(here, file), file, /^\d+ checks$/)),
    ...(await bundleWpt()).map(({ name, file }) => runOwn(name, file, /^\d+ files, \d+ subtests pass, /)),
  ]);
} catch (error) {
  console.error((error as Error).message);
  isFine = false;
} finally {
  if (flags.includes("--keep")) console.log(out);
  else rmSync(out, { recursive: true });
}
process.exit(isFine ? 0 : 1);

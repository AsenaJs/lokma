/**
 * Makes what `../v8.c` includes: the addon of `test/v8` in both builds and the one beside this file, the scripts that
 * use them, and what Node prints for the same scripts.
 *
 *     bun prepare.ts <output directory>
 *
 * The headers are those of Node 26: `$NODE_HEADERS`, what a build of Bun has fetched, or the system's.
 */
import { existsSync, mkdirSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { homedir } from "node:os";
import path from "node:path";

const abi = 147;
const output = path.resolve(process.argv[2]!);
const suite = path.resolve(import.meta.dir, "../../../../test/v8/v8-module");
mkdirSync(output, { recursive: true });

function headers(): string {
  const cache = path.join(homedir(), ".bun/build-cache");
  const fetched = existsSync(cache) ? readdirSync(cache).filter(name => name.startsWith("nodejs-headers-")) : [];
  const candidates = [
    process.env.NODE_HEADERS,
    ...fetched.map(name => path.join(cache, name, "include/node")),
    "/usr/include/node",
  ];
  for (const candidate of candidates) {
    const version = candidate && path.join(candidate, "node_version.h");
    if (version && existsSync(version) && readFileSync(version, "utf8").includes(`NODE_MODULE_VERSION ${abi}`)) {
      return candidate;
    }
  }
  console.error(`No headers of Node with NODE_MODULE_VERSION ${abi}. Set NODE_HEADERS to the folder of node.h`);
  process.exit(1);
}

const include = headers();

/** The names of V8 that an addon does not find in itself come from the program that loads it. The linker of macOS has to be told. */
const undefinedNames = process.platform === "darwin" ? ["-undefined", "dynamic_lookup"] : [];

async function library(source: string, name: string, flags: string[]): Promise<string> {
  const file = path.join(output, name);
  const command = ["clang++", "-std=c++20", "-shared", "-fPIC", "-g1", "-w", `-I${include}`, ...undefinedNames, ...flags, source, "-o", file];
  if ((await Bun.spawn(command, { stdout: "inherit", stderr: "inherit" }).exited) !== 0) process.exit(1);
  return file;
}

const moduleName = "-DNODE_GYP_MODULE_NAME=v8tests";
const [release, debug, own, wide] = await Promise.all([
  library(path.join(suite, "main.cpp"), "release.node", ["-O2", moduleName]),
  library(path.join(suite, "main.cpp"), "debug.node", ["-O0", "-DDEBUG", moduleName]),
  library(path.join(import.meta.dir, "addon.cpp"), "own.node", ["-O2", "-DNODE_GYP_MODULE_NAME=own"]),
  library(path.join(import.meta.dir, "wide.cpp"), "wide.node", ["-O2", "-DNODE_GYP_MODULE_NAME=wide"]),
  library(path.join(import.meta.dir, "layout.cpp"), "layout.o", ["-c"]),
]);

const scripts = {
  V8_TEST_MODULE: readFileSync(path.join(suite, "module.js"), "utf8"),
  V8_TEST_CASES: readFileSync(path.join(import.meta.dir, "cases.js"), "utf8"),
  V8_TEST_WIDE: readFileSync(path.join(import.meta.dir, "wide.js"), "utf8"),
  V8_TEST_CHECKS: readFileSync(path.join(import.meta.dir, "checks.js"), "utf8"),
};

function nodeWithAbi(): string {
  const node = Bun.which("node");
  const asked = node ? Bun.spawnSync([node, "-p", "process.versions.modules"]) : null;
  if (asked?.success && asked.stdout.toString().trim() === String(abi)) return node!;
  console.error(`The expected output comes from Node with NODE_MODULE_VERSION ${abi}, which is not in PATH as node`);
  process.exit(1);
}

writeFileSync(
  path.join(output, "main.js"),
  `const wrapped = "(function (module, require) {" + ${JSON.stringify(scripts.V8_TEST_MODULE)} + "})";
const make = require("node:vm").runInThisContext(wrapped, { filename: "/tests/module.js" });
const module_ = {};
make(module_, name => (name === "node:path" ? require(name) : require(${JSON.stringify(release)})));
const { cases, run } = require(${JSON.stringify(path.join(import.meta.dir, "cases.js"))});
const tests = module_.exports(false);
for (let i = 0; i < cases.length; i++) run(tests, i);
`,
);
writeFileSync(
  path.join(output, "own.js"),
  `const print = (...values) => console.log(values.map(String).join(" "));
const rest = require(${JSON.stringify(path.join(import.meta.dir, "checks.js"))})(require(${JSON.stringify(own)}), globalThis.gc, print);
setTimeout(() => { globalThis.gc(); setTimeout(rest, 10); }, 10);
`,
);

writeFileSync(
  path.join(output, "wide.js"),
  `setImmediate(require(${JSON.stringify(path.join(import.meta.dir, "wide.js"))})(require(${JSON.stringify(wide)}), line => console.log(line)));\n`,
);

const host = nodeWithAbi();

async function printed(script: string): Promise<string> {
  const name = path.join(output, `${script}.out`);
  writeFileSync(name, "");
  const file = Bun.file(name);
  const child = Bun.spawn([host, "--expose-gc", path.join(output, script)], { stdout: file, stderr: "inherit" });
  if ((await child.exited) !== 0) process.exit(1);
  return file.text();
}

const [expected, checked, widely] = await Promise.all([printed("main.js"), printed("own.js"), printed("wide.js")]);

const texts = {
  V8_TEST_RELEASE: release,
  V8_TEST_DEBUG: debug,
  V8_TEST_OWN: own,
  V8_TEST_WIDE_ADDON: wide,
  V8_TEST_WIDE_EXPECTED: widely,
  V8_TEST_EXPECTED: expected,
  V8_TEST_CHECKED: checked,
  ...scripts,
};

/** A C string of the UTF-8 bytes, one literal for each line. */
function literal(text: string): string {
  const escaped = (byte: number) => `\\${byte.toString(8).padStart(3, "0")}`;
  const plain = (byte: number) => byte >= 0x20 && byte < 0x7f && byte !== 0x22 && byte !== 0x5c && byte !== 0x3f;
  return text
    .split(/(?<=\n)/)
    .map(line => `"${Array.from(Buffer.from(line), it => (plain(it) ? String.fromCharCode(it) : escaped(it))).join("")}"`)
    .join(" ");
}

writeFileSync(
  path.join(output, "expected.h"),
  Object.entries(texts)
    .map(([name, value]) => `#define ${name} ${literal(value)}\n`)
    .join(""),
);

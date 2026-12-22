/**
 * Makes what `../bindgen.c` includes: the C of the bindings of `src/jsc/bindgen_test.bind.ts`, and Bun's own
 * `test/internal/bindgen.test.ts` as one script.
 *
 *     bun prepare.ts <output directory>
 */
import assert from "node:assert";
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import path from "node:path";
import { createHashTables } from "../../../codegen/create-hash-table.ts";
import errors from "../../../jsc/bindings/ErrorCode.ts";

const output = path.resolve(process.argv[2]!);
const root = path.resolve(import.meta.dir, "../../../..");
mkdirSync(output, { recursive: true });

/** Schemas of Web APIs, of which the shape is compared with Bun's. Each needs no other schema. */
const web = [
  "src/jsc/webcore/Event.bind.ts",
  "src/jsc/webcore/FetchHeaders.bind.ts",
  "src/runtime/node/MIMEType.bind.ts",
];
const blob = path.join(output, "Blob.bind.ts");
const library = path.join(root, "src/codegen/bindgen-lib.ts");
writeFileSync(
  blob,
  readFileSync(path.join(import.meta.dir, "blob-schema.ts"), "utf8").replace(
    /"[^"]*bindgen-lib\.ts"/,
    JSON.stringify(library),
  ),
);
const sources = [path.join(root, "src/jsc/bindgen_test.bind.ts"), blob, ...web.map(file => path.join(root, file))];
const generator = Bun.spawnSync({
  cmd: [
    process.execPath,
    path.join(root, "src/codegen/bindgen.ts"),
    "--engine=quickjs",
    `--sources=${sources.map(file => `test=${file}`)}`,
    `--codegen-path=${output}`,
    `--types-path=${path.join(output, "types")}`,
  ],
  stderr: "inherit",
  stdout: "inherit",
});
if (generator.exitCode !== 0) process.exit(1);

const thunks = readFileSync(path.join(output, "generated_bindgen_test.rs"), "utf8");
const assertThunkCalls = (thunk: string, callee: string) => {
  const [body = ""] = thunks.match(new RegExp(`^( *)pub fn ${thunk}\\(.*\\n[\\s\\S]*?^\\1\\}`, "m")) ?? [];
  assert(body.includes(`${callee}(`), `the Rust thunk ${thunk} does not call ${callee}`);
};
assertThunkCalls("Bun__Bindgen__KeyClass__call", "<crate::blob::Key>::doubled");
assertThunkCalls("Bun__Bindgen__TestTriangleClass__construct", "<crate::bindgen_test::TestShape>::triangle");

const internals = readFileSync(path.join(root, "src/js/internal-for-testing.ts"), "utf8");
const bindings = [...internals.matchAll(/(\w+): \$bindgen\(\s*"bindgen_test\.bind\.ts",\s*"(\w+)",?\s*\)/g)];
writeFileSync(
  path.join(output, "bindings.h"),
  bindings.map(([, name, member]) => `BINDING(${name}, js2native_bindgen_bindgen_test_${member})\n`).join(""),
);
writeFileSync(
  path.join(output, "codes.h"),
  errors.map(([code, type, name]) => `CODE("${code}", "${type.name}", "${name ?? type.name}")\n`).join(""),
);

const table = `@begin everyKindOfRow
  increment   Bun::Bindgen::Generated::BindgenTest::jsIncrement                DontDelete|Function 1
  builtin     JSBuiltin                                                        Function|Builtin 0
  Counter     Bun::Bindgen::Generated::BindgenTest::getTestCounterConstructor  DontEnum|PropertyCallback
  seven       7                                                                ReadOnly|DontDelete|ConstantInteger
  level       jsLevel                                                          DontDelete|CustomAccessor
  depth       jsLevel                                                          ReadOnly|CustomAccessor
  width       Bun::Bindgen::Generated::Table::jsWidth                          DontDelete|CustomAccessor
@end`;
writeFileSync(path.join(output, "table.h"), createHashTables(table, process.platform, "quickjs"));

/** The functions of Rust that the C of `web` calls, but for those that web.h has. */
const written = readFileSync(path.join(import.meta.dir, "web.h"), "utf8");
const unreached = web.flatMap(file => {
  const stem = path.join(output, `Generated${path.basename(file, ".bind.ts")}`);
  const text = readFileSync(`${stem}.h`, "utf8") + readFileSync(`${stem}.c`, "utf8");
  const defined = new Set(Array.from(text.matchAll(/^.*?(\w+)\(.*\)\n\{/gm), ([, name]) => name));
  return Array.from(
    text.matchAll(/^(?:(extern const size_t )(\w+)|.*?\b(Bun__\w+)\(.*\));$/gm),
    ([, size, constant, name]) =>
      size ? `UNREACHED_SIZE(${constant})` : defined.has(name) || written.includes(name!) ? "" : `UNREACHED(${name})`,
  );
});
writeFileSync(path.join(output, "unreached.h"), [...new Set(unreached)].join("\n") + "\n");

const modules: Record<string, string> = {
  "bun:internal-for-testing": "export const bindgen = host.bindgen;",
  "bun:jsc": "export const { estimateShallowMemoryUsageOf, heapStats } = host;",
  "bun:test": "export const { describe, expect, it } = host;",
  "harness": "export const { runWithError } = host; export const bunEnv = {}, bunExe = null, tempDir = null;",
  "node:assert":
    "const assert = (ok, message) => { if (!ok) throw new Error(message); }; assert.fail = message => assert(false, message); export default assert;",
  "node:net": "export const BlockList = null, SocketAddress = null;",
  "node:path": "export const join = null;",
  "node:util":
    "export const { inspect } = host; export const MIMEParams = null, MIMEType = null; export default { inspect };",
  "node:vm": "export default null;",
};
const built = await Bun.build({
  entrypoints: [path.join(import.meta.dir, "host.ts")],
  target: "browser",
  format: "iife",
  define: { "import.meta.path": "null" },
  plugins: [
    {
      name: "the modules of Bun",
      setup(build) {
        const names = Object.keys(modules).map(name => name.replace(/[/:]/g, "\\$&"));
        build.onResolve({ filter: new RegExp(`^(${names.join("|")})$`) }, ({ path }) => ({ path, namespace: "host" }));
        build.onLoad({ filter: /./, namespace: "host" }, ({ path }) => ({ contents: modules[path]!, loader: "js" }));
      },
    },
  ],
});
if (!built.success) throw new AggregateError(built.logs);
const script = await built.outputs[0]!.text();
writeFileSync(
  path.join(output, "cases.h"),
  `"use strict";\n${script}`.replace(/.*\n?/g, line => line && `${JSON.stringify(line)}\n`),
);

import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";
import { join, posix } from "node:path";

const TIMEOUT = 120_000;

async function run(cmd: string[], cwd: string) {
  await using proc = Bun.spawn({ cmd, cwd, env: bunEnv, stdout: "pipe", stderr: "pipe" });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  return { stdout, stderr, exitCode };
}

const marks = ["CONFIG", "DEEP", "SECRET", "OUTSIDE", "GENERATOR"].map(name => `mark-${name}-6c1e`);

describe.concurrent("the files that fork() names in an executable", () => {
  test.each([
    ["build", "--compile", "--aot"],
    ["compile"],
  ])(
    "are the ones that reach a call, not every string of the module (%s)",
    async (...build: string[]) => {
      using dir = tempDir("lokma-forked-files", {
        "src/app.ts": `import { fork } from "node:child_process";
if (process.env.IS_CHILD) process.exit(7);
const configs = ["app.config.ts", "secret.local.js", "../outside.ts", "tools", "gen.js"];
const child = fork(new URL("./child.ts", import.meta.url), [], { env: { ...process.env, IS_CHILD: "1" } });
child.on("exit", code => console.log("exit", code, configs.length));
`,
        "src/child.ts": `console.log("child ran");\nprocess.disconnect();\n`,
        "src/app.config.ts": `import "./lib/deep.ts";\nconsole.log("${marks[0]}");\n`,
        "src/lib/deep.ts": `console.log("${marks[1]}");\n`,
        "src/secret.local.js": `console.log("${marks[2]}");\n`,
        "outside.ts": `console.log("${marks[3]}");\n`,
        "src/tools/gen.js": `console.log("${marks[4]}");\n`,
      });
      const source = join(String(dir), "src");
      const executable = join(String(dir), "app");
      const built = await run([bunExe(), ...build, "./app.ts", "--outfile", executable], source);
      expect({ exitCode: built.exitCode, errors: built.stderr.match(/^error.*$/gm) }).toEqual({
        exitCode: 0,
        errors: null,
      });
      const bytes = Buffer.from(await Bun.file(executable).arrayBuffer());
      expect(marks.filter(mark => bytes.includes(mark))).toEqual([]);
      const asked = build.includes("--aot");
      expect(built.stdout.match(/^fork: .*$/gm)).toEqual(asked ? ["fork: compiled in ./child.ts"] : null);
      if (!asked) return;
      expect(await run([executable], String(dir))).toEqual({
        stdout: "child ran\nexit 0 5\n",
        stderr: "",
        exitCode: 0,
      });
    },
    TIMEOUT,
  );

  test(
    "a file that the program imports and forks is started as its own, also below a folder like node_modules_demo",
    async () => {
      using dir = tempDir("lokma-forked-imported", {
        "node_modules_demo/app.ts": `import { fork } from "node:child_process";
import { word } from "./worker.ts";
if (process.env.IS_CHILD) process.exit(7);
const child = fork(new URL("./worker.ts", import.meta.url), [], { env: { ...process.env, IS_CHILD: "1" } });
child.on("exit", code => console.log(word, "exit", code));
`,
        "node_modules_demo/worker.ts": `export const word = "imported";
if (process.env.IS_CHILD) {
  console.log("worker");
  process.disconnect();
}
`,
      });
      const source = join(String(dir), "node_modules_demo");
      const executable = join(String(dir), "app");
      const built = await run([bunExe(), "build", "--compile", "--aot", "./app.ts", "--outfile", executable], source);
      expect({ exitCode: built.exitCode, errors: built.stderr.match(/^error.*$/gm) }).toEqual({
        exitCode: 0,
        errors: null,
      });
      expect(built.stdout.match(/^fork: .*$/gm)).toEqual(["fork: compiled in ./worker.ts"]);
      expect(await run([executable], String(dir))).toEqual({
        stdout: "worker\nimported exit 0\n",
        stderr: "",
        exitCode: 0,
      });
    },
    TIMEOUT,
  );

  test(
    "a path that hangs on the module does not look at cwd, and one without an extension is found",
    async () => {
      using dir = tempDir("lokma-forked-anchored", {
        "app.mjs": `import { fork } from "node:child_process";
import path from "node:path";
if (process.env.IS_CHILD) process.exit(7);
const env = { ...process.env, IS_CHILD: "1" };
const ended = child => new Promise(done => child.on("exit", code => done(console.log("exit", code))));
await ended(fork(path.join(import.meta.dirname, "kid.js"), [], { cwd: "sub", env }));
await ended(fork("./server", [], { env }));
`,
        "kid.js": `console.log("kid");\nprocess.disconnect();\n`,
        "sub/kid.js": `console.log("sub kid");\nprocess.disconnect();\n`,
        "server.js": `console.log("server");\nprocess.disconnect();\n`,
      });
      const executable = join(String(dir), "app");
      const built = await run([bunExe(), "build", "--compile", "--aot", "./app.mjs", "--outfile", executable], String(dir));
      expect({ exitCode: built.exitCode, errors: built.stderr.match(/^error.*$/gm) }).toEqual({
        exitCode: 0,
        errors: null,
      });
      expect(built.stdout.match(/^fork: .*$/gm)).toEqual(["fork: compiled in ./kid.js, ./server.js"]);
      expect(await run([executable], String(dir))).toEqual({
        stdout: "kid\nexit 0\nserver\nexit 0\n",
        stderr: "",
        exitCode: 0,
      });
    },
    TIMEOUT,
  );

  test(
    "a forked file that cannot be built says why it is in the build",
    async () => {
      using dir = tempDir("lokma-forked-broken", {
        "app.ts": `import { fork } from "node:child_process";
if (process.argv[2] === "go") fork("./bad.js");
`,
        "bad.js": `import "_nowhere";\n`,
      });
      const executable = join(String(dir), "app");
      const built = await run([bunExe(), "build", "--compile", "--aot", "./app.ts", "--outfile", executable], String(dir));
      expect(built.stderr).toContain("_nowhere");
      expect(built.stderr).toContain("./bad.js is compiled in because ./app.ts forks it");
      expect(built.exitCode).toBe(1);
    },
    TIMEOUT,
  );

  test(
    "a file that only a list names does not end the build",
    async () => {
      using dir = tempDir("lokma-forked-unbuildable", {
        "app.ts": `import { fork } from "node:child_process";
const known = ["vite.config.ts"];
if (process.argv[2] === "go") fork(process.argv[3]);
console.log("fine", known.length);
`,
        "vite.config.ts": `import x from "_nowhere";\nexport default x;\n`,
      });
      const executable = join(String(dir), "app");
      const built = await run([bunExe(), "build", "--compile", "--aot", "./app.ts", "--outfile", executable], String(dir));
      expect({ exitCode: built.exitCode, errors: built.stderr.match(/^error.*$/gm) }).toEqual({
        exitCode: 0,
        errors: null,
      });
      expect(await run([executable], String(dir))).toEqual({ stdout: "fine 1\n", stderr: "", exitCode: 0 });
    },
    TIMEOUT,
  );

  test(
    "a Bun.build is compared with its own files only",
    async () => {
      using dir = tempDir("lokma-forked-own-files", {
        "helper.ts": `console.log("helper");\n`,
        "app.ts": `import helper from "./dist/helper" with { type: "file" };
import { word } from "./word";
console.log(word, typeof helper);
`,
        "word.ts": `export const word = "app";\n`,
        "build.ts": `const one = async (entry: string, outfile: string, aot: unknown = true) => {
  try {
    await Bun.build({ entrypoints: [entry], compile: { outfile, aot } } as any);
    console.log("built", outfile);
  } catch (error) {
    console.log(error.errors.map(it => it.message.replaceAll(process.cwd() + "/", "")).join());
  }
};
await one("./helper.ts", "./dist/helper");
await one("./app.ts", "./dist/app");
await one("./helper.ts", "./dist/helper");
await one("./helper.ts", "./helper.ts");
await one("./app.ts", "./word.ts");
await one("./app.ts", "./word.ts", { allowCodeFromDisk: true });
`,
      });
      const choose = "Choose another path with compile.outfile\n";
      const { stdout, exitCode } = await run([bunExe(), "build.ts"], String(dir));
      expect({ stdout, exitCode }).toEqual({
        stdout:
          "built ./dist/helper\nbuilt ./dist/app\nbuilt ./dist/helper\n" +
          `the executable would overwrite helper.ts, which is an entry point. ${choose}` +
          `the executable would overwrite word.ts, which is part of the program. ${choose}`.repeat(2),
        exitCode: 0,
      });
      expect(await Bun.file(join(String(dir), "word.ts")).text()).toBe(`export const word = "app";\n`);
    },
    TIMEOUT,
  );
});

const SHARED = `import { fork } from "node:child_process";
import * as cp from "node:child_process";
import cluster from "node:cluster";
import path from "node:path";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
`;

const CANDIDATES = [
  "kid.js",
  "sub/kid.js",
  "a.js",
  "b.js",
  "x.js",
  "y.js",
  "w.js",
  "a/w.js",
  "b/w.js",
  "x/a.js",
  "y/b.js",
  "lib/kid.js",
  "sub/lib/kid.js",
  "server.js",
  "my kid.js",
  "ä.js",
  "config.js",
  "secret.js",
  "dead.js",
];

/** A case is a line `=== name | what is right | flags` and then the text of a module. */
async function cases() {
  const text = await Bun.file(join(import.meta.dir, "lokma-forked-cases.txt")).text();
  return text
    .split(/^=== /m)
    .filter(Boolean)
    .map((block, index) => {
      const end = block.indexOf("\n");
      const [name, right, flags = ""] = block.slice(0, end).split("|").map(field => field.trim());
      const unread = Number(/\[unread at (\d+) call/.exec(right)?.[1] ?? 0);
      const named = right.replace(/\s*\[unread.*$/, "");
      const files = (named === "nothing" || named === "DOES NOT PARSE" ? "" : named)
        .split(", ")
        .filter(Boolean)
        .flatMap(entry => {
          const [file, folder = "."] = entry.split(" in ");
          if (file.startsWith("/")) return [];
          const found = posix.join(folder.startsWith("/") ? "." : folder, file);
          return [posix.extname(found) ? found : `${found}.js`];
        });
      const extension = flags.includes("tsx") ? "tsx" : flags.includes("ts") ? "ts" : "mjs";
      return {
        name,
        flags,
        unread,
        files: [...new Set(files)].filter(file => CANDIDATES.includes(file)).sort(),
        folder: `c${index}`,
        entry: `c${index}/app.${extension}`,
        text: block.slice(end + 1).replace("@import\n", SHARED),
      };
    });
}

describe.concurrent.each([
  ["", []],
  ["min", ["--minify-syntax"]],
  ["cjs", ["--bytecode"]],
])("the calls of fork() that the build reads from the tree %s", (flag, flags) => {
  test(
    "bring in the files of the cases, and count the paths that cannot be read",
    async () => {
      const all = await cases();
      const chosen = all.filter(
        it => !it.flags.includes("fails") && it.flags.includes("min") === (flag === "min") && it.flags.includes("cjs") === (flag === "cjs"),
      );
      const files: Record<string, string> = {
        "node_modules/pkg/index.js": `console.log("pkg");\n`,
        "node_modules/react/jsx-runtime.js": `export const jsx = () => {}; export const jsxs = jsx; export const Fragment = 0;\n`,
        "node_modules/react/jsx-dev-runtime.js": `export const jsxDEV = () => {}; export const Fragment = 0;\n`,
        "app.ts": chosen.map(it => `import "./${it.entry}";\n`).join(""),
      };
      const mark = (folder: string, file: string) => `mark<${folder}:${file}>`;
      for (const it of chosen) {
        files[it.entry] = it.text;
        files[`${it.folder}/own.js`] = `export const fork = () => {};\n`;
        files[`${it.folder}/s.js`] = `export default "s";\n`;
        for (const file of CANDIDATES) files[`${it.folder}/${file}`] = `console.log("${mark(it.folder, file)}");\n`;
      }
      using dir = tempDir("lokma-forked-cases", files);
      const executable = join(String(dir), "out");
      const built = await run(
        [bunExe(), "build", "--compile", "--aot", ...flags, "./app.ts", "--outfile", executable],
        String(dir),
      );
      expect({ exitCode: built.exitCode, errors: built.stderr.match(/^error.*$/gm) }).toEqual({
        exitCode: 0,
        errors: null,
      });
      const bytes = Buffer.from(await Bun.file(executable).arrayBuffer());
      const found = Object.fromEntries(
        chosen.map(it => [it.name, CANDIDATES.filter(file => bytes.includes(mark(it.folder, file))).sort()]),
      );
      expect(found).toEqual(Object.fromEntries(chosen.map(it => [it.name, it.files])));
      const unread = chosen.reduce((sum, it) => sum + it.unread, 0);
      const more = unread < 2 ? "" : unread === 2 ? ", and at 1 more call" : `, and at ${unread - 1} more calls`;
      const lines = built.stdout.match(/^fork: the path at .*$/gm);
      expect(lines?.map(line => line.replace(/^.* cannot be read/, "")) ?? []).toEqual(
        unread ? [`${more}. Name such a file as another entry point`] : [],
      );
    },
    TIMEOUT * 3,
  );
});

test(
  "a module that does not parse fails the build of a program with fork()",
  async () => {
    const broken = (await cases()).filter(it => it.flags.includes("fails"));
    expect(broken.length).toBeGreaterThan(0);
    for (const it of broken) {
      using dir = tempDir("lokma-forked-broken-case", { [it.entry]: it.text, [`${it.folder}/a.js`]: "" });
      const executable = join(String(dir), "out");
      const built = await run(
        [bunExe(), "build", "--compile", "--aot", `./${it.entry}`, "--outfile", executable],
        String(dir),
      );
      expect({ name: it.name, exitCode: built.exitCode }).toEqual({ name: it.name, exitCode: 1 });
    }
  },
  TIMEOUT,
);

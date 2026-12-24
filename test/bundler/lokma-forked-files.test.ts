import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";
import { join } from "node:path";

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
    "are the ones that reach a call, not every string of the module (%s %s %s)",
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
      expect(await run([executable], String(dir))).toEqual({
        stdout: "child ran\nexit 0 5\n",
        stderr: "",
        exitCode: 0,
      });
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
        "build.ts": `const one = async (entry: string, outfile: string) => {
  try {
    await Bun.build({ entrypoints: [entry], compile: { outfile, aot: true } } as any);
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
`,
      });
      const choose = "Choose another path with compile.outfile\n";
      const { stdout, exitCode } = await run([bunExe(), "build.ts"], String(dir));
      expect({ stdout, exitCode }).toEqual({
        stdout:
          "built ./dist/helper\nbuilt ./dist/app\nbuilt ./dist/helper\n" +
          `the executable would overwrite helper.ts, which is an entry point. ${choose}` +
          `the executable would overwrite word.ts, which is part of the program. ${choose}`,
        exitCode: 0,
      });
      expect(await Bun.file(join(String(dir), "word.ts")).text()).toBe(`export const word = "app";\n`);
    },
    TIMEOUT,
  );
});

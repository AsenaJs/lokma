import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";
import { symlinkSync } from "node:fs";
import { join } from "node:path";

const TIMEOUT = 120_000;

async function run(cmd: string[], cwd: string) {
  await using proc = Bun.spawn({ cmd, cwd, env: bunEnv, stdout: "pipe", stderr: "pipe" });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  return { stdout, stderr, exitCode };
}

const builder = `const one = async (entrypoints: string[], outfile: string, rest: object = {}, aot: unknown = true) => {
  try {
    await Bun.build({ entrypoints, compile: { outfile, aot, ...rest } } as any);
    return "built " + outfile;
  } catch (error) {
    return error.errors.map(it => it.message.replaceAll(process.cwd() + "/", "")).join();
  }
};
`;

const refused = (name: string, role: string) =>
  `the executable would overwrite ${name}, which is ${role}. Choose another path with compile.outfile`;
const entry = (name: string) => refused(name, "an entry point");
const part = (name: string) => refused(name, "part of the program");

async function said(files: Record<string, string>, steps: string) {
  using dir = tempDir("lokma-own-files", { ...files, "build.ts": builder + steps });
  const { stdout, stderr, exitCode } = await run([bunExe(), "build.ts"], String(dir));
  const kept: Record<string, string> = {};
  for (const name of Object.keys(files)) kept[name] = await Bun.file(join(String(dir), name)).text();
  return { said: stdout.split("\n").filter(Boolean), stderr, exitCode, kept };
}

describe.concurrent("an executable of Bun.build with aot never replaces a file of its own program", () => {
  test(
    "an entry point, an imported file, an embedded file and a file of an asset folder are kept",
    async () => {
      const files = {
        "app.ts": `import { word } from "./word";
import data from "./data.bin" with { type: "file" };
console.log(word, data);
`,
        "word.ts": `export const word = "app";\n`,
        "data.bin": "data",
        "client/asset.txt": "asset",
      };
      const result = await said(
        files,
        `console.log(await one(["./app.ts"], "./app.ts"));
console.log(await one(["./app.ts"], "./word.ts"));
console.log(await one(["./app.ts"], "./data.bin"));
console.log(await one(["./app.ts"], "./client/asset.txt", { assets: ["./client"] }));
console.log(await one(["./app.ts"], "./word.ts", {}, { allowCodeFromDisk: true }));
`,
      );
      expect(result).toEqual({
        said: [entry("app.ts"), part("word.ts"), part("data.bin"), part("client/asset.txt"), part("word.ts")],
        stderr: "",
        exitCode: 0,
        kept: files,
      });
    },
    TIMEOUT,
  );

  test(
    "an asset that is a link to the outfile is kept, and a folder beside an asset folder is not inside of it",
    async () => {
      using dir = tempDir("lokma-own-files-assets", {
        "app.ts": `console.log("app");\n`,
        "data.bin": "data",
        "client/a.txt": "a",
        "client2/x": "x",
        "build.ts":
          builder +
          `console.log(await one(["./app.ts"], "./data.bin", { assets: ["./alias.bin"] }));
console.log(await one(["./app.ts"], "./client2/x", { assets: ["./client"] }));
`,
      });
      symlinkSync("data.bin", join(String(dir), "alias.bin"));
      const { stdout, stderr, exitCode } = await run([bunExe(), "build.ts"], String(dir));
      expect({ said: stdout.split("\n").filter(Boolean), stderr, exitCode }).toEqual({
        said: [part("data.bin"), "built ./client2/x"],
        stderr: "",
        exitCode: 0,
      });
      expect(await Bun.file(join(String(dir), "data.bin")).text()).toBe("data");
    },
    TIMEOUT,
  );

  test(
    "a file that another build has read is not one of its own",
    async () => {
      const files = {
        "helper.ts": `console.log("helper");\n`,
        "app.ts": `import helper from "./dist/helper" with { type: "file" };\nconsole.log(typeof helper);\n`,
        "b.ts": `console.log("b");\n`,
        "c.ts": `import { x } from "./x";\nconsole.log(x);\n`,
        "x.ts": `export const x = "x";\n`,
        "a.ts": `console.log("a");\n`,
      };
      const result = await said(
        files,
        `console.log(await one(["./helper.ts"], "./dist/helper"));
console.log(await one(["./app.ts"], "./dist/app"));
console.log(await one(["./helper.ts"], "./dist/helper"));
console.log(await one(["./b.ts", "./c.ts"], "./dist/b"));
console.log(await one(["./a.ts", "./b.ts"], "./x.ts"));
`,
      );
      expect({ said: result.said, stderr: result.stderr, exitCode: result.exitCode }).toEqual({
        said: ["built ./dist/helper", "built ./dist/app", "built ./dist/helper", "built ./dist/b", "built ./x.ts"],
        stderr: "",
        exitCode: 0,
      });
    },
    TIMEOUT,
  );

  test(
    "two builds at the same time with the same first entry each keep their own files",
    async () => {
      const files = {
        "main.ts": `console.log("main");\n`,
        "left.ts": `import { l } from "./only-left";\nconsole.log(l);\n`,
        "right.ts": `import { r } from "./only-right";\nconsole.log(r);\n`,
        "only-left.ts": `export const l = "l";\n`,
        "only-right.ts": `export const r = "r";\n`,
      };
      const result = await said(
        files,
        `for (const line of await Promise.all([
  one(["./main.ts", "./left.ts"], "./only-left.ts"),
  one(["./main.ts", "./right.ts"], "./only-right.ts"),
]))
  console.log(line);
`,
      );
      expect(result).toEqual({
        said: [part("only-left.ts"), part("only-right.ts")],
        stderr: "",
        exitCode: 0,
        kept: files,
      });
    },
    TIMEOUT,
  );
});

test(
  "bun build --compile --aot keeps the files of its program",
  async () => {
    using dir = tempDir("lokma-own-files-cli", {
      "app.ts": `import { word } from "./word";\nconsole.log(word);\n`,
      "word.ts": `export const word = "app";\n`,
    });
    const built = await run([bunExe(), "build", "--compile", "--aot", "./app.ts", "--outfile", "word.ts"], String(dir));
    expect(built.stderr).toContain("the executable would overwrite word.ts, which is part of the program");
    expect(built.exitCode).toBe(1);
    expect(await Bun.file(join(String(dir), "word.ts")).text()).toBe(`export const word = "app";\n`);
  },
  TIMEOUT,
);

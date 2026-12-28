import { describe, expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import { bunEnv, bunExe, tempDir } from "harness";
import { join } from "node:path";

/// `program` writes to `target`, or to its standard output, through writers that it does not keep.
async function run(program: string) {
  using dir = tempDir("dropped-writer", {
    "out.txt": "",
    "main.mjs": `
      import fs from "node:fs";
      import { join } from "node:path";
      const target = join(import.meta.dir, "out.txt");
      const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
      ${program}
    `,
  });
  await using child = Bun.spawn({
    cmd: [bunExe(), "main.mjs"],
    cwd: String(dir),
    env: bunEnv,
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([child.stdout.text(), child.stderr.text(), child.exited]);
  return { stdout, stderr, exitCode, file: readFileSync(join(String(dir), "out.txt"), "utf8") };
}

describe.concurrent("what was written through a writer that nobody keeps", () => {
  test.each([
    ["is in the file after the turn", `(() => { Bun.file(target).writer().write("abc"); })(); await wait(50);`, "abc"],
    [
      "is there by the next immediate",
      `(() => { Bun.file(target).writer().write("abc"); })();
       await new Promise(resolve => setImmediate(resolve));
       if (fs.readFileSync(target, "utf8") !== "abc") process.exit(1);`,
      "abc",
    ],
    [
      "is there after an awaited write",
      `await (async () => { await Bun.file(target).writer().write("abc"); })(); await wait(50);`,
      "abc",
    ],
    [
      "is whole after two turns",
      `let writer = Bun.file(target).writer(); writer.write("ab"); await null; writer.write("cd"); writer = null; await wait(50);`,
      "abcd",
    ],
    [
      "is there behind a flush",
      `let writer = Bun.file(target).writer(); writer.write("ab"); await writer.flush(); writer.write("cd"); writer = null;
       await wait(50);`,
      "abcd",
    ],
    [
      "is there when the writer is of a descriptor",
      `const fd = fs.openSync(target, "w"); (() => { Bun.file(fd).writer().write("abc"); })(); await wait(50); fs.closeSync(fd);`,
      "abc",
    ],
    [
      "is there when the writer was unref'd",
      `(() => { const writer = Bun.file(target).writer(); writer.unref(); writer.write("abc"); })(); await wait(50);`,
      "abc",
    ],
    ["is there when the program exits", `(() => { Bun.file(target).writer().write("abc"); })(); process.exit(0);`, "abc"],
    [
      "is there when it was a worker",
      `import { Worker } from "node:worker_threads";
       const code = "(() => { Bun.file(" + JSON.stringify(target) + ").writer().write('abc'); })(); setTimeout(() => {}, 30)";
       await new Promise(resolve => new Worker(code, { eval: true }).on("exit", resolve));`,
      "abc",
    ],
    [
      "is there when many were dropped",
      `for (let i = 0; i < 200; i++) Bun.file(target + i).writer().write("number " + i);
       await wait(50);
       let all = 0;
       for (let i = 0; i < 200; i++) all += fs.readFileSync(target + i, "utf8") === "number " + i;
       fs.writeFileSync(target, String(all));`,
      "200",
    ],
  ])("%s", async (_, program, file) => {
    expect(await run(program)).toEqual({ stdout: "", stderr: "", exitCode: 0, file });
  });

  test.each([
    ["goes on", `await wait(50);`],
    ["exits", `process.exit(0);`],
  ])("comes out of the standard output of a program that %s", async (_, rest) => {
    const program = `(() => { Bun.stdout.writer().write("abc"); })(); ${rest}`;
    expect(await run(program)).toEqual({ stdout: "abc", stderr: "", exitCode: 0, file: "" });
  });
});

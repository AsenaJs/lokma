import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";

const hooked = (body: string, entry: string) => `
  const { Readable } = require("stream");
  const on = Readable.prototype.on;
  let calls = 0;
  Readable.prototype.on = function (...args) {
    if (!calls++) {
      try { ${body} } catch (error) { console.log("require threw", error.constructor.name, error.message); }
    }
    return on.apply(this, args);
  };
  import("${entry}").then(() => console.log("imported"), error => console.log("rejected", error.constructor.name, error.message));
`;

async function lines(files: Record<string, string>) {
  using dir = tempDir("lokma-lazy-export-link", files);
  await using proc = Bun.spawn({
    cmd: [bunExe(), "main.cjs"],
    cwd: String(dir),
    env: bunEnv,
    stdin: "ignore",
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  expect(stderr).toBe("");
  expect(exitCode).toBe(0);
  return stdout.trim().split("\n");
}

describe.concurrent("an export whose getter loads who imports it", () => {
  test("the module itself", async () => {
    const thrown = "ReferenceError Cannot access 'stdin' before initialization.";
    expect(
      await lines({
        "main.cjs": hooked(`console.log("required", require("./m.mjs").v);`, "./m.mjs"),
        "m.mjs": `import { stdin } from "node:process"; export const v = typeof stdin;`,
      }),
    ).toEqual([`require threw ${thrown}`, `rejected ${thrown}`]);
  });

  test("a module of a cycle with it", async () => {
    const thrown = "ReferenceError Cannot access 'y' before initialization.";
    expect(
      await lines({
        "main.cjs": hooked(`console.log("required", require("./y.mjs").y);`, "./x.mjs"),
        "x.mjs": `import { y } from "./y.mjs"; import { stdin } from "node:process"; export const x = 1; console.log(y, typeof stdin);`,
        "y.mjs": `import "./x.mjs"; export const y = 2;`,
      }),
    ).toEqual([`require threw ${thrown}`, `rejected ${thrown}`]);
  });
});

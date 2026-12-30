import { expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";

test("a getter of a builtin can load what its importer waits for and run the jobs", async () => {
  using dir = tempDir("lokma-builtin-getter-runs-jobs", {
    "main.mjs": `
      import { drainMicrotasks } from "bun:jsc";
      import { createRequire } from "node:module";
      const require = createRequire(import.meta.url);
      Object.defineProperty(require("node:fs"), "promises", {
        configurable: true,
        enumerable: true,
        get() {
          require("./other.mjs");
          drainMicrotasks();
          return "read";
        },
      });
      console.log((await import("./importer.mjs")).seen);
    `,
    "importer.mjs": `import "./other.mjs"; import { promises } from "node:fs"; export const seen = promises;`,
    "other.mjs": `export {};`,
  });
  await using proc = Bun.spawn({
    cmd: [bunExe(), "main.mjs"],
    cwd: String(dir),
    env: bunEnv,
    stdin: "ignore",
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  expect(stderr).toBe("");
  expect(stdout).toBe("read\n");
  expect(exitCode).toBe(0);
});

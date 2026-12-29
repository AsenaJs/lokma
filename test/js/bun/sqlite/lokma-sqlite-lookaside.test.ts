import { expect, test } from "bun:test";
import { bunEnv, bunExe, isASAN, isDebug, isLinux } from "harness";

test.skipIf(!isLinux || isASAN || isDebug)("the statements of db.exec() take SQLite's lookaside slots", async () => {
  await using proc = Bun.spawn({
    cmd: [
      bunExe(),
      "-e",
      `
        const { Database } = require("bun:sqlite");
        const { heapStats } = require("bun:jsc");
        const db = new Database(":memory:");
        const text = Buffer.alloc(800 * 9, "select 1;").toString();
        let fewest = Infinity;
        for (let i = 0; i < 5; i++) {
          const before = heapStats().mimalloc.malloc_normal_count;
          db.exec(text);
          fewest = Math.min(fewest, heapStats().mimalloc.malloc_normal_count - before);
        }
        console.log(fewest);
      `,
    ],
    env: bunEnv,
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  expect(stderr).toBe("");
  expect(Number(stdout)).toBeLessThan(800);
  expect(exitCode).toBe(0);
});

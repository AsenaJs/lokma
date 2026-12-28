import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, isDebug, tempDir } from "harness";

const rounds = isDebug ? 10 : 40;

const main = `
  const { Worker } = require("node:worker_threads");
  const { join } = require("node:path");
  const [, , name, rounds] = process.argv;
  const endOne = (round, index) => new Promise(resolve => {
    const worker = new Worker(join(__dirname, "worker.js"), { workerData: { name, round }, stderr: true, stdout: true });
    let hasBegun = false;
    worker.on("message", () => {
      hasBegun = true;
      if (index % 2) worker.terminate();
      else setTimeout(() => worker.terminate(), round % 3);
    });
    worker.on("error", () => {});
    worker.on("exit", () => {
      if (!hasBegun) console.log("a worker ended before its message");
      resolve();
    });
  });
  (async () => {
    for (let round = 0; round < Number(rounds); round++)
      await Promise.all([0, 1, 2, 3].map(index => endOne(round, index)));
    console.log("all ended");
    process.exit(0);
  })();
`;

const worker = `
  const { parentPort, workerData } = require("node:worker_threads");
  const { name, round } = workerData;
  const whileItIsEnded = action => () => {
    parentPort.postMessage(1);
    const start = performance.now() + (round % 40) / 20;
    while (performance.now() < start);
    action();
  };
  const first = {
    "process.emitWarning": () => process.emitWarning("one"),
    "url.parse": () => require("node:url").parse("http://a/b"),
    "a rejection": () => void Promise.reject(new Error("nobody handles it")),
    "process.nextTick": () => process.nextTick(() => process.emitWarning("in a tick")),
    "an exit handler": () => process.on("exit", () => process.emitWarning("at the end")),
    "the first process.nextTick": whileItIsEnded(() => process.nextTick(() => {})),
    "the first process.emitWarning": whileItIsEnded(() => process.emitWarning("one")),
  };
  first[name]();
  parentPort.postMessage(1);
`;

describe.concurrent("a worker that is terminated while it does for the first time", () => {
  test.each([
    "process.emitWarning",
    "url.parse",
    "a rejection",
    "process.nextTick",
    "an exit handler",
    "the first process.nextTick",
    "the first process.emitWarning",
  ])(
    "%s ends alone",
    async name => {
      using dir = tempDir("worker-ends-while-it-warns", { "main.js": main, "worker.js": worker });
      await using process = Bun.spawn({
        cmd: [bunExe(), "main.js", name, String(rounds)],
        cwd: String(dir),
        env: bunEnv,
        stdout: "pipe",
        stderr: "pipe",
      });
      const [stdout, stderr, exitCode] = await Promise.all([
        process.stdout.text(),
        process.stderr.text(),
        process.exited,
      ]);
      expect(stderr).not.toContain("panic");
      expect(stdout).toBe("all ended\n");
      expect(exitCode).toBe(0);
    },
    60_000,
  );
});

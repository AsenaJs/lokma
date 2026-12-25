import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";

const program = `
  import { Worker, isMainThread, parentPort, workerData } from "node:worker_threads";

  const self = new URL(import.meta.url);
  const start = (name, flag, index) => new Worker(self, { workerData: { name, flag, index }, stdout: true, stderr: true });

  const inWorker = {
    "after the request"() {
      Bun.sleepSync(100);
      process.exit(7);
    },
    "at the same time"(index) {
      for (let i = 0; i < index * 2000; i++) globalThis.kept = { i };
      process.exit(7);
    },
    "terminate twice"() {
      Bun.sleepSync(20);
      process.exit(7);
    },
    "during the start"() {
      process.exit(7);
    },
    "an error"(index) {
      Bun.sleepSync(index * 5);
      throw new Error("at the same moment");
    },
    "exit after an error"() {
      Bun.sleepSync(20);
      try {
        throw new Error("caught");
      } catch {
        process.exit(7);
      }
    },
    "a loop of clones"(index) {
      const value = [{ a: [1] }, new Map([[1, { a: 1 }]]), new Date(), { view: new Uint8Array(4) }][index];
      for (;;) structuredClone(value);
    },
  };

  async function end(name, flag, index) {
    const worker = start(name, flag, index);
    const exits = [];
    const exit = new Promise(resolve => worker.on("exit", code => resolve(exits.push(code))));
    worker.on("error", () => {});
    if (name !== "during the start") await new Promise(resolve => worker.once("message", resolve));
    const ends = [worker.terminate()];
    if (name === "terminate twice") ends.push(worker.terminate());
    await Promise.all([exit, ...ends]);
    if (exits.length !== 1) throw new Error("exit came " + exits.length + " times");
  }

  if (isMainThread || workerData.nested) {
    const { name, rounds } = isMainThread ? { name: process.argv[2], rounds: Number(process.argv[3]) } : workerData;
    if (isMainThread && process.argv[4] === "nested") {
      const outer = new Worker(self, { workerData: { nested: true, name, rounds } });
      outer.on("message", text => console.log(text));
      outer.on("exit", code => console.log("outer", code));
    } else {
      const flag = new Int32Array(new SharedArrayBuffer(4));
      const limit = setTimeout(() => {
        console.log(Atomics.load(flag, 0) ? "a script runs on" : "a worker does not end");
        process.reallyExit(3);
      }, 20_000);
      for (let round = 0; round < rounds; round++)
        await Promise.all([0, 1, 2, 3].map(index => end(name, flag, index)));
      clearTimeout(limit);
      const text = Atomics.load(flag, 0) ? "a script ran on" : "all ended";
      if (isMainThread) console.log(text);
      else {
        parentPort.postMessage(text);
        process.exit(5);
      }
    }
  } else {
    parentPort.postMessage("here");
    inWorker[workerData.name](workerData.index);
    for (;;) Atomics.add(workerData.flag, 0, 1);
  }
`;

describe.concurrent("a worker that is terminated, with process.exit() or in a native function, ends", () => {
  const names = [
    "after the request",
    "at the same time",
    "terminate twice",
    "during the start",
    "an error",
    "exit after an error",
    "a loop of clones",
  ];
  test.each(names.flatMap(name => [[name, "main"] as const, [name, "nested"] as const]))(
    "%s, in a worker of the %s thread",
    async (name, place) => {
      using dir = tempDir("process-exit-terminated", { "main.mjs": program });
      await using child = Bun.spawn({
        cmd: [bunExe(), "main.mjs", name, "8", place],
        cwd: String(dir),
        env: bunEnv,
        stdout: "pipe",
        stderr: "pipe",
        timeout: 40_000,
      });
      const [stdout, stderr, exitCode] = await Promise.all([child.stdout.text(), child.stderr.text(), child.exited]);
      expect(stderr).toBe("");
      expect(stdout).toBe(place === "nested" ? "all ended\nouter 5\n" : "all ended\n");
      expect(exitCode).toBe(0);
    },
    60_000,
  );
});

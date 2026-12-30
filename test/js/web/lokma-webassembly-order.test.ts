import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";

const empty = "new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0])";

async function lines(source: string) {
  using dir = tempDir("lokma-webassembly-order", { "main.mjs": source });
  await using proc = Bun.spawn({
    cmd: [bunExe(), "main.mjs"],
    cwd: String(dir),
    env: bunEnv,
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  expect(stderr).toBe("");
  expect(exitCode).toBe(0);
  return stdout.trim().split("\n");
}

describe.concurrent("the order in which WebAssembly promises settle", () => {
  test("instantiate of a module comes before an immediate that was queued first", async () => {
    expect(
      await lines(`
        const module = new WebAssembly.Module(${empty});
        setImmediate(() => console.log("immediate"));
        WebAssembly.instantiate(module).then(() => console.log("instantiated"));
      `),
    ).toEqual(["instantiated", "immediate"]);
  });

  test("a wrong argument is rejected at once", async () => {
    expect(
      await lines(`
        WebAssembly.compile(5).catch(() => console.log("rejected"));
        queueMicrotask(() => console.log("micro"));
      `),
    ).toEqual(["rejected", "micro"]);
  });

  test("an unhandled CompileError is told before the immediates", async () => {
    expect(
      await lines(`
        process.on("unhandledRejection", () => console.log("unhandled"));
        WebAssembly.compile(new Uint8Array(9));
        setImmediate(() => console.log("immediate"));
      `),
    ).toEqual(["unhandled", "immediate"]);
  });

  test("a loop that awaits instantiate leaves the timers and immediates their turn", async () => {
    const all = await lines(`
      const module = new WebAssembly.Module(${empty});
      let done = false;
      setTimeout(() => { console.log("timer"); done = true; }, 5);
      setImmediate(() => console.log("immediate"));
      while (!done) await WebAssembly.instantiate(module);
    `);
    expect(all.sort()).toEqual(["immediate", "timer"]);
  });

  test("values and CompileErrors come after the microtasks and before the immediates", async () => {
    const all = await lines(`
      const say = name => () => console.log(name);
      const imports = new WebAssembly.Module(
        new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 1, 4, 1, 96, 0, 0, 2, 7, 1, 1, 109, 1, 102, 0, 0]),
      );
      setImmediate(say("immediate"));
      WebAssembly.compile(${empty}).then(say("compiled"));
      WebAssembly.instantiate(${empty}).then(say("instantiated"));
      WebAssembly.compile(new Uint8Array(9)).catch(say("bad bytes"));
      WebAssembly.compile(5).catch(say("no buffer"));
      WebAssembly.instantiate(new WebAssembly.Module(${empty}), 5).catch(say("no object"));
      WebAssembly.instantiate(imports).catch(say("no imports"));
      queueMicrotask(say("micro"));
      (async () => {
        for (let i = 0; i < 1000; i++) await null;
        console.log("microtasks");
      })();
    `);
    expect(all.slice(0, 5)).toEqual(["no buffer", "no object", "no imports", "micro", "microtasks"]);
    expect(all.slice(5, 8).sort()).toEqual(["bad bytes", "compiled", "instantiated"]);
    expect(all.slice(8)).toEqual(["immediate"]);
  });
});

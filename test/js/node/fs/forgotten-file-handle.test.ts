import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, isWindows, tempDir } from "harness";

const start = `
  import { open } from "node:fs/promises";
  import fs from "node:fs";
  const file = process.argv[1];
  const inode = fs.statSync(file).ino;
  const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
  const errors = [];
  const listen = () => process.on("uncaughtException", error => errors.push(error.code));
  const isOpen = fd => {
    try {
      return fs.fstatSync(fd).ino === inode;
    } catch {
      return false;
    }
  };
`;

async function run(program: string, limit?: number) {
  using dir = tempDir("forgotten-file-handle", { "main.mjs": start + program });
  const cmd = [bunExe(), "main.mjs"];
  await using process = Bun.spawn({
    cmd: limit ? ["sh", "-c", `ulimit -n ${limit}; exec "$@"`, "sh", ...cmd] : cmd,
    cwd: String(dir),
    env: bunEnv,
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([process.stdout.text(), process.stderr.text(), process.exited]);
  return { stdout, stderr, exitCode };
}

const fine = (stdout: string) => ({ stdout, stderr: "", exitCode: 0 });

describe.concurrent("a FileHandle that nobody closes", () => {
  test("does not fail a program that ends", async () => {
    const program = `
      const size = (await (await open(file)).stat()).size;
      const text = await (await open(file)).readFile("utf8");
      const { bytesRead } = await (await open(file)).read(Buffer.alloc(9), 0, 9, 0);
      console.log(size === text.length, bytesRead);
    `;
    expect(await run(program)).toEqual(fine("true 9\n"));
  });

  test("leaves its descriptor open for the program", async () => {
    const program = `
      const { fd } = await open(file);
      await wait(20);
      console.log(fs.readSync(fd, Buffer.alloc(5), 0, 5, 0));
    `;
    expect(await run(program)).toEqual(fine("5\n"));
  });

  test("does not fail a program that has used it for long", async () => {
    const program = `
      async function main() {
        const handle = await open(file);
        await wait(2500);
        return (await handle.read(Buffer.alloc(7), 0, 7, 0)).bytesRead;
      }
      console.log(await main());
    `;
    expect(await run(program)).toEqual(fine("7\n"));
  });

  const forget = `
    listen();
    const fd = await (async () => {
      const handle = await open(file);
      await handle.stat();
      return handle.fd;
    })();
  `;

  test("is closed by a collection, with an error", async () => {
    const program = `${forget}
      for (let i = 0; i < 40 && errors.length === 0; i++) {
        Bun.gc(true);
        await wait(10);
      }
      console.log(isOpen(fd), errors.join());
    `;
    expect(await run(program)).toEqual(fine("false ERR_INVALID_STATE\n"));
  });

  test("is closed in a program that goes on, with an error", async () => {
    const program = `${forget}
      for (let i = 0; i < 400 && errors.length === 0; i++) await wait(25);
      console.log(isOpen(fd), errors.join());
    `;
    expect(await run(program)).toEqual(fine("false ERR_INVALID_STATE\n"));
  }, 20_000);

  test.skipIf(isWindows)("does not use up the descriptors beside other work", async () => {
    const program = `
      listen();
      let read = 0;
      for (let i = 0; i < 3000; i++) {
        read += (await (await open(file)).stat()).size > 0;
        const rows = [];
        for (let j = 0; j < 400; j++) rows.push({ j, text: "row " + j });
        JSON.stringify(rows);
        if (i % 50 === 0) await wait(0);
      }
      for (let i = 0; i < 400 && errors.length === 0; i++) await wait(25);
      console.log(read, new Set(errors).size);
    `;
    expect(await run(program, 1024)).toEqual(fine("3000 1\n"));
  }, 20_000);

  test.skipIf(isWindows)("does not fail a program that forgets many and ends", async () => {
    const program = `
      let read = 0;
      for (let i = 0; i < 1000; i++) read += (await (await open(file)).stat()).size > 0;
      console.log(read);
    `;
    expect(await run(program, 1024)).toEqual(fine("1000\n"));
  });

  test.skipIf(isWindows)("leaves many descriptors open for the program", async () => {
    const program = `
      const all = [];
      for (let i = 0; i < 600; i++) all.push((await open(file)).fd);
      console.log(all.filter(isOpen).length);
    `;
    expect(await run(program, 1024)).toEqual(fine("600\n"));
  });

  test("is not seen by fake timers", async () => {
    using dir = tempDir("forgotten-file-handle", {
      "fake.test.js": `
        import { expect, test, vi } from "bun:test";
        import { open } from "node:fs/promises";
        test("counts no timer", async () => {
          vi.useFakeTimers();
          const { size } = await (await open(import.meta.path)).stat();
          await new Promise(resolve => process.nextTick(resolve));
          expect(size).toBeGreaterThan(0);
          expect(vi.getTimerCount()).toBe(0);
          vi.advanceTimersByTime(10_000);
          vi.useRealTimers();
        });
      `,
    });
    await using process = Bun.spawn({
      cmd: [bunExe(), "test", "fake.test.js"],
      cwd: String(dir),
      env: bunEnv,
      stdout: "ignore",
      stderr: "pipe",
    });
    const [stderr, exitCode] = await Promise.all([process.stderr.text(), process.exited]);
    expect(stderr).toContain("1 pass");
    expect(exitCode).toBe(0);
  });
});

test("a FileHandle that was closed says nothing, and its number belongs to the next file", async () => {
  const program = `
    listen();
    const fd = await (async () => {
      const handle = await open(file);
      const { fd } = handle;
      await handle.close();
      return fd;
    })();
    const mine = fs.openSync(file, "r");
    for (let i = 0; i < 5; i++) {
      Bun.gc(true);
      await wait(5);
    }
    console.log(mine === fd, isOpen(mine), errors.length);
  `;
  expect(await run(program)).toEqual(fine("true true 0\n"));
});

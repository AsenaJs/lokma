import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";
import { canTrim } from "./compile-trim-features";

const guard = `if (process.env.COMPILE_DEFAULTS_CHILD) { console.log("the program started itself"); process.exit(9); }`;
const childEnv = `{ ...process.env, COMPILE_DEFAULTS_CHILD: "1" }`;
const keepsCommandLine = "the command line stays because the program can run a script on disk: ";

async function buildAndRun(files: Record<string, string>) {
  using dir = tempDir("compile-defaults", files);
  const cwd = String(dir);
  await using build = Bun.spawn({
    cmd: [bunExe(), "build", "--compile", "app.ts", "--outfile", "app"],
    cwd,
    env: bunEnv,
    stdout: "pipe",
    stderr: "pipe",
  });
  const [buildStdout, buildStderr, buildExitCode] = await Promise.all([
    build.stdout.text(),
    build.stderr.text(),
    build.exited,
  ]);
  expect(buildStderr).not.toContain("error:");
  expect(buildExitCode).toBe(0);

  await using program = Bun.spawn({ cmd: [`${cwd}/app`], cwd, env: bunEnv, stdout: "pipe", stderr: "pipe" });
  const [stdout, stderr, exitCode] = await Promise.all([
    program.stdout.text(),
    program.stderr.text(),
    program.exited,
  ]);
  const line = buildStdout.split("\n").find(line => line.startsWith("trim: left out ")) ?? "";
  return { stdout, stderr, exitCode, line };
}

describe.skipIf(!canTrim)("build --compile without a flag", () => {
  test("fork of a script on disk", async () => {
    const result = await buildAndRun({
      "app.ts": `${guard}
        import { fork } from "node:child_process";
        fork("./child.js", [], { env: ${childEnv} }).on("exit", code => console.log("exit", code));
      `,
      "child.js": `console.log("child");`,
    });
    expect(result.stdout).toBe("child\nexit 0\n");
    expect(result.line).toContain(`${keepsCommandLine}fork at `);
    expect(result.exitCode).toBe(0);
  });

  test("cluster with a script on disk", async () => {
    const result = await buildAndRun({
      "app.ts": `${guard}
        import cluster from "node:cluster";
        cluster.setupPrimary({ exec: "./child.js" });
        cluster.fork({ COMPILE_DEFAULTS_CHILD: "1" }).on("exit", code => console.log("exit", code));
      `,
      "child.js": `console.log("child"); process.exit(0);`,
    });
    expect(result.stdout).toBe("child\nexit 0\n");
    expect(result.line).toContain(`${keepsCommandLine}fork at `);
    expect(result.exitCode).toBe(0);
  });

  test("BUN_BE_BUN runs a script on disk", async () => {
    const result = await buildAndRun({
      "app.ts": `${guard}
        const env = { ...process.env, COMPILE_DEFAULTS_CHILD: "1", BUN_BE_BUN: "1" };
        const run = Bun.spawnSync([process.execPath, "./child.js"], { env, stdout: "inherit", stderr: "inherit" });
        console.log("exit", run.exitCode);
      `,
      "child.js": `console.log("child");`,
    });
    expect(result.stdout).toBe("child\nexit 0\n");
    expect(result.line).toContain(`${keepsCommandLine}BUN_BE_BUN at `);
    expect(result.exitCode).toBe(0);
  });

  test("a Worker of a script on disk", async () => {
    const result = await buildAndRun({
      "app.ts": `${guard}
        const worker = new Worker(process.cwd() + "/worker.js");
        worker.onmessage = event => {
          console.log(event.data);
          worker.terminate();
        };
      `,
      "worker.js": `postMessage("from the worker");`,
    });
    expect(result.stdout).toBe("from the worker\n");
    expect(result.line).toContain("Bun's command line");
    expect(result.exitCode).toBe(0);
  });

  test("mock of node:test stays in a program that forks", async () => {
    const result = await buildAndRun({
      "app.ts": `${guard}
        import { fork } from "node:child_process";
        import { mock } from "node:test";
        const spy = mock.fn(() => 1);
        spy();
        console.log(spy.mock.callCount());
        fork("./child.js", [], { env: ${childEnv} }).on("exit", code => console.log("exit", code));
      `,
      "child.js": `console.log("child");`,
    });
    expect(result.stdout).toBe("1\nchild\nexit 0\n");
    expect(result.line).toContain("trim: left out the linter, the formatter, the type checker and bunfig.toml");
    expect(result.exitCode).toBe(0);
  });

  test("mock of bun:test stays", async () => {
    const result = await buildAndRun({
      "app.ts": `${guard}
        import { mock } from "bun:test";
        const spy = mock(() => 42);
        console.log(spy(), spy.mock.calls.length);
      `,
    });
    expect(result.stdout).toBe("42 1\n");
    expect(result.line).toContain("Bun's command line");
    expect(result.exitCode).toBe(0);
  });

  test("Bun.build with check finds a type error", async () => {
    const result = await buildAndRun({
      "app.ts": `${guard}
        const built = await Bun.build({ entrypoints: ["./broken.ts"], check: true, throw: false });
        console.log(built.success, built.logs.map(log => log.message).join("\\n").includes("TS2322"));
      `,
      "broken.ts": `const count: number = "text";\nexport default count;`,
    });
    expect(result.stdout).toBe("false true\n");
    expect(result.line).toContain("the command line stays because the program builds at run time: Bun.build at ");
    expect(result.exitCode).toBe(0);
  });

  test("image() of a Blob", async () => {
    const png = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==";
    const result = await buildAndRun({
      "app.ts": `${guard}
        const blob = new Blob([Buffer.from("${png}", "base64")]);
        const { width, height, format } = await blob.image().metadata();
        console.log(width, height, format);
      `,
    });
    expect(result.stdout).toBe("1 1 png\n");
    expect(result.line).not.toMatch(/\bImage\b/);
    expect(result.exitCode).toBe(0);
  });

  test("a program that starts nothing loses the command line and what it does not reach", async () => {
    const result = await buildAndRun({ "app.ts": `${guard}\nconsole.log("hello");` });
    expect(result.stdout).toBe("hello\n");
    expect(result.line).toContain("Bun's command line");
    expect(result.line).toContain("as no code arrives that the build has not seen");
    expect(result.exitCode).toBe(0);
  });
});

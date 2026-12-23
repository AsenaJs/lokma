// What `bun build --compile --sealed` leaves out of a program, and that the program does what it did before.
import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";
import { canTrim } from "./compile-trim-features";

async function buildAndRun(source: string) {
  using dir = tempDir("compile-sealed", { "app.ts": source });
  const cwd = String(dir);
  await using build = Bun.spawn({
    cmd: [bunExe(), "build", "--compile", "--sealed", "app.ts", "--outfile", "app"],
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
  const report = buildStdout.split("\n").find(line => line.startsWith("sealed: ")) ?? "";
  const [leftOut = "", keptBecause = ""] = report.replace("sealed: left out ", "").split("; kept because ");
  return { stdout, stderr, exitCode, leftOut: leftOut.split(", "), keptBecause };
}

describe.skipIf(!canTrim)("build --compile --sealed", () => {
  test("hello leaves out every part that it does not name", async () => {
    const result = await buildAndRun(`console.log("hello");`);
    expect(result.stdout).toBe("hello\n");
    expect(result.leftOut).toEqual(expect.arrayContaining(["Sqlite", "Sockets", "WebSocket", "Bundler", "Glob"]));
    expect(result.keptBecause).toBe("");
    expect(result.exitCode).toBe(0);
  });

  test("a server and its fetch", async () => {
    const result = await buildAndRun(`
      using server = Bun.serve({ port: 0, fetch: request => new Response(new URL(request.url).pathname) });
      console.log(await (await fetch(new URL("/answered", server.url))).text());
    `);
    expect(result.stdout).toBe("/answered\n");
    expect(result.leftOut).toEqual(expect.arrayContaining(["Sqlite", "Sockets", "WebSocket"]));
    expect(result.keptBecause).toBe("");
    expect(result.exitCode).toBe(0);
  });

  test("bun:sqlite stays in a program that imports it", async () => {
    const result = await buildAndRun(`
      import { Database } from "bun:sqlite";
      console.log(new Database(":memory:").query("select 42 as n").get());
    `);
    expect(result.stdout).toBe("{\n  n: 42,\n}\n");
    expect(result.leftOut).not.toContain("Sqlite");
    expect(result.leftOut).toContain("Valkey");
    expect(result.keptBecause).toBe("");
    expect(result.exitCode).toBe(0);
  });

  test("a computed name on Bun keeps everything that a property of Bun leads to", async () => {
    const result = await buildAndRun(`
      const name = ["escape", "HTML"].join("");
      console.log((Bun as any)[name]("<a>"));
    `);
    expect(result.stdout).toBe("&lt;a&gt;\n");
    expect(result.leftOut).not.toContain("EscapeHtml");
    expect(result.leftOut).toContain("NodeHttp2");
    expect(result.keptBecause).toContain("all of Bun");
    expect(result.exitCode).toBe(0);
  });

  test("node:zlib", async () => {
    const result = await buildAndRun(`
      import { brotliCompressSync, brotliDecompressSync, gunzipSync, gzipSync } from "node:zlib";
      console.log(String(gunzipSync(gzipSync("gzip"))), String(brotliDecompressSync(brotliCompressSync("brotli"))));
    `);
    expect(result.stdout).toBe("gzip brotli\n");
    expect(result.keptBecause).toBe("");
    expect(result.exitCode).toBe(0);
  });

  test("a require of a computed name keeps every built-in module", async () => {
    const result = await buildAndRun(`
      console.log(typeof require(["node", "dns"].join(":")).lookup);
    `);
    expect(result.stdout).toBe("function\n");
    expect(result.leftOut).not.toContain("Dns");
    expect(result.leftOut).toContain("Valkey");
    expect(result.keptBecause).toContain("require of a computed name");
    expect(result.exitCode).toBe(0);
  });

  test("a part that was left out throws an error that names it", async () => {
    const result = await buildAndRun(`
      try {
        eval("new Bun.Glob('*')");
      } catch (error: any) {
        console.log(error.code, error.message.includes("Bun.Glob"));
      }
    `);
    expect(result.stdout).toBe("ERR_FEATURE_REMOVED true\n");
    expect(result.exitCode).toBe(0);
  });
});

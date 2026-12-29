import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";
import { canTrim } from "./compile-trim-features";

async function buildAndRun(
  source: string,
  { flags = ["--sealed", "--no-cut"], files = {} as Record<string, string>, runner = [] as string[] } = {},
) {
  using dir = tempDir("compile-sealed", { ...files, "app.ts": source });
  const cwd = String(dir);
  await using build = Bun.spawn({
    cmd: [bunExe(), "build", "--compile", ...flags, "app.ts", "--outfile", "app"],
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

  await using program = Bun.spawn({
    cmd: [...runner, `${cwd}/app`],
    cwd,
    env: { ...bunEnv, KID_RUNNER: bunExe() },
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([program.stdout.text(), program.stderr.text(), program.exited]);
  const report = buildStdout.split("\n").find(line => line.startsWith("sealed: ")) ?? "";
  const [leftOut = "", keptBecause = ""] = report.replace("sealed: left out ", "").split("; kept because ");
  return { stdout, stderr, exitCode, leftOut: leftOut.split(", "), keptBecause };
}

const SENDS_A_SERVER = `
  const net = require("node:net");
  const server = net.createServer().listen(0, "127.0.0.1", () => {
    process.send("srv", server, () => setTimeout(() => process.exit(0), 200));
  });
`;

const SENDS_TO_THE_PROGRAM = `
  const net = require("node:net");
  const { spawn } = require("node:child_process");
  const [what, app] = process.argv.slice(2);
  const child = spawn(app, [], { stdio: ["ignore", "inherit", "inherit", "ipc"], serialization: "json" });
  child.on("exit", code => {
    console.log("exit", code);
    process.exit(0);
  });
  const server = net.createServer(socket => child.send("sock", socket));
  server.listen(0, "127.0.0.1", () => {
    if (what === "socket") net.connect(server.address().port, "127.0.0.1").on("error", () => {});
    else child.send("srv", server, () => server.close());
  });
`;

describe.skipIf(!canTrim)("a handle that another process sends", () => {
  describe.each([
    ["--compile", []],
    ["--compile --sealed", ["--sealed"]],
    ["--compile --sealed --no-cut", ["--sealed", "--no-cut"]],
  ])("%s", (_, flags) => {
    test.each([
      [
        "takes",
        `ipc(message, child, handle: any) {
          console.log("got", message, handle?.constructor?.name);
          handle?.close?.();
        }`,
        "got srv Server\nended 0\n",
      ],
      [
        "does not take",
        `ipc() {
          console.log("got");
        }`,
        "got\nended 0\n",
      ],
    ])("reaches a parent whose ipc handler %s the handle", async (_, handler, printed) => {
      const result = await buildAndRun(
        `
          const child = Bun.spawn({
            cmd: [process.env.KID_RUNNER!, "kid.js"],
            stdio: ["ignore", "inherit", "inherit"],
            ${handler},
          });
          console.log("ended", await child.exited);
          process.exit(0);
        `,
        { flags, files: { "kid.js": SENDS_A_SERVER } },
      );
      expect(result.stdout).toBe(printed);
      expect(result.exitCode).toBe(0);
    });

    describe.each(["socket", "server"])("a %s", what => {
      const runner = [bunExe(), "parent.js", what];
      const files = { "parent.js": SENDS_TO_THE_PROGRAM };

      test.each([
        [
          "takes the message only",
          `process.on("message", message => {
            console.log("child", message);
            setTimeout(() => process.exit(4), 300);
          });`,
          what === "socket" ? "child sock\nexit 4\n" : "child srv\nexit 4\n",
        ],
        [
          "takes the handle",
          `process.on("message", (message, handle: any) => {
            console.log("child", message, handle?.constructor?.name);
            setTimeout(() => process.exit(4), 300);
          });`,
          what === "socket" ? "child sock Socket\nexit 4\n" : "child srv Server\nexit 4\n",
        ],
        [
          "only sends",
          `process.send!("up");
          setTimeout(() => process.exit(4), 600);`,
          "exit 4\n",
        ],
      ])("reaches a child that %s", async (_, source, printed) => {
        const result = await buildAndRun(source, { flags, files, runner });
        expect(result.stdout).toBe(printed);
        expect(result.exitCode).toBe(0);
      });
    });
  });
});

describe.skipIf(!canTrim)("build --compile --sealed --no-cut", () => {
  test("hello leaves out every part that it does not name", async () => {
    const result = await buildAndRun(`console.log("hello");`);
    expect(result.stdout).toBe("hello\n");
    expect(result.leftOut).toEqual(expect.arrayContaining(["Sqlite", "Sockets", "WebSocket", "Bundler", "Glob"]));
    expect(result.keptBecause).toBe("");
    expect(result.exitCode).toBe(0);
  });

  test.each([
    [
      "listens for a signal and reads error.message",
      `process.on("SIGTERM", () => {});
      console.log(new Error("hello").message);`,
    ],
    ["spawns without a channel", `await Bun.spawn({ cmd: ["true"] }).exited; console.log("hello");`],
  ])("a program that %s leaves the sockets out", async (_, source) => {
    const result = await buildAndRun(source);
    expect(result.stdout).toBe("hello\n");
    expect(result.leftOut).toContain("Sockets");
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
    expect(result.leftOut).toContain("HtmlRewriter");
    expect(result.keptBecause).toContain("require of a computed name");
    expect(result.exitCode).toBe(0);
  });

  test("an import() of a computed name keeps every built-in module", async () => {
    const result = await buildAndRun(`
      const load = (name: string) => import(name).then(module => typeof module.default, () => "missing");
      console.log(await load(["node", "crypto"].join(":")), await load(["bun", "sqlite"].join(":")));
    `);
    expect(result.stdout).toBe("object function\n");
    expect(result.keptBecause).toContain("import() of a computed name");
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

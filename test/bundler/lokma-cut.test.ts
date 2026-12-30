import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, isLinux, isMusl, tempDir, tls } from "harness";
import { statSync } from "node:fs";
import { join } from "node:path";
import { canTrim } from "./compile-trim-features";

async function run(cmd: string[], cwd: string) {
  await using child = Bun.spawn({ cmd, cwd, env: bunEnv, stdout: "pipe", stderr: "pipe" });
  const [stdout, stderr, exitCode] = await Promise.all([child.stdout.text(), child.stderr.text(), child.exited]);
  return { stdout, stderr, exitCode };
}

const buildAndRun = (source: string, ...flags: string[]) => buildFilesAndRun({ "app.ts": source }, ...flags);

async function buildFilesAndRun(files: Record<string, string>, ...flags: string[]) {
  using dir = tempDir("lokma-cut", files);
  const cwd = String(dir);
  const cmd = [bunExe(), "build", "--compile", "--sealed", ...flags, "app.ts", "--outfile", "app"];
  const build = await run(cmd, cwd);
  expect(build.stderr).not.toContain("error:");
  expect(build.exitCode).toBe(0);
  return { build, size: statSync(join(cwd, "app")).size, ...(await run([join(cwd, "app")], cwd)) };
}

const asksForSqlite = `
  const name = ["bun", "sqlite"].join(":");
  try {
    console.log(typeof require(name).Database);
  } catch (error: any) {
    console.log(error.message);
  }
`;

describe.skipIf(!canTrim || !isLinux || process.arch !== "x64" || isMusl)("the runtime that --sealed writes for a program", () => {
  test("is a small part of the whole one", async () => {
    const [cut, whole] = await Promise.all([
      buildAndRun(`console.log("hello");`),
      buildAndRun(`console.log("hello");`, "--no-cut"),
    ]);
    expect([cut.stdout, cut.exitCode]).toEqual(["hello\n", 0]);
    expect([whole.stdout, whole.exitCode]).toEqual(["hello\n", 0]);
    expect(cut.size).toBeLessThan(whole.size / 3);
    expect(cut.build.stdout).toContain("sealed: the runtime of this program has ");
    expect(whole.build.stdout).toContain("sealed: left out ");
  });

  test("names a part that is missing, and --keep brings it back", async () => {
    const missing = await buildAndRun(asksForSqlite, "--only-named-modules");
    expect(missing.stdout).toContain("bun:sqlite was left out of this executable");
    expect(missing.stdout).toContain("--keep=bun:sqlite");
    expect(missing.exitCode).toBe(0);
    const kept = await buildAndRun(asksForSqlite, "--only-named-modules", "--keep=bun:sqlite");
    expect([kept.stdout, kept.exitCode]).toEqual(["function\n", 0]);
  });

  test("is never trimmed as well", async () => {
    const [cut, trimmed] = await Promise.all([
      buildAndRun(asksForSqlite, "--only-named-modules", "--trim"),
      buildAndRun(asksForSqlite, "--only-named-modules", "--trim", "--no-cut"),
    ]);
    expect(cut.stdout).toContain("bun:sqlite was left out of this executable");
    expect(trimmed.stdout).not.toContain("was left out of this executable");
    expect([cut.exitCode, trimmed.exitCode]).toEqual([0, 0]);
  });

  test("keeps what options that it cannot read may ask for, and says so", async () => {
    const { build, stdout, exitCode } = await buildAndRun(`
      const options = JSON.parse('{"port":0,"' + ["ht", "tp2"].join("") + '":true}');
      using server = Bun.serve({ ...options, fetch: () => new Response("served") });
      console.log(await (await fetch(server.url)).text());
    `);
    expect(build.stderr).toContain("http2, http3, perMessageDeflate stay in the program");
    expect(build.stderr).toContain("because Bun.serve gets options that are not written out where it is called");
    expect([stdout, exitCode]).toEqual(["served\n", 0]);
  });

  test("a name that can be any module keeps them all, and an option takes that back", async () => {
    const source = `
      const load = (name: string) => import(name).then(module => typeof module.default, error => error.message);
      for (const name of [["node", "zlib"], ["bun", "sqlite"], ["bun", "test"]]) console.log(await load(name.join(":")));
    `;
    const whole = await buildAndRun(source);
    expect(whole.build.stderr).toContain("the program loads a module by a computed name at app.ts:2");
    expect(whole.build.stderr).toContain("--only-named-modules");
    const [zlib, sqlite, runner] = whole.stdout.split("\n");
    expect([zlib, sqlite]).toEqual(["object", "function"]);
    expect(runner).toContain("bun:test was left out of this executable");
    const named = await buildAndRun(source, "--only-named-modules");
    expect(named.build.stderr).not.toContain("--only-named-modules");
    expect(named.stdout).toContain("node:zlib was left out of this executable");
    expect(named.exitCode).toBe(0);
  });

  test("data loads from disk, code is refused aloud, and only a file that is missing is not found", async () => {
    const files = {
      "app.ts": `
        const load = (name: string) => {
          try {
            return require(process.cwd() + "/" + name).a;
          } catch (error: any) {
            return error.code;
          }
        };
        console.log(["one.json", "two.toml", "three.yaml", "four.json5", "code.js", "none.toml", "none.js"].map(load).join());
      `,
      "one.json": `{"a":1}`,
      "two.toml": `a = 2`,
      "three.yaml": `a: 3`,
      "four.json5": `{a:4}`,
      "code.js": `exports.a = 5`,
    };
    for (const flags of [[], ["--only-named-modules"], ["--no-cut", "--only-named-modules"]]) {
      const { stdout, stderr } = await buildFilesAndRun(files, ...flags);
      expect(stdout).toBe("1,2,3,4,ERR_FEATURE_REMOVED,MODULE_NOT_FOUND,MODULE_NOT_FOUND\n");
      expect(stderr).toContain("code.js': it isn't in this executable");
      expect(stderr).not.toContain("none");
    }
    const { stdout, stderr } = await buildFilesAndRun(files, "--no-cut");
    expect({ stdout, stderr }).toEqual({ stdout: "1,2,3,4,5,MODULE_NOT_FOUND,MODULE_NOT_FOUND\n", stderr: "" });
  });

  test("a name that is only looked for keeps no module", async () => {
    const { build, stdout } = await buildAndRun(`
      const find = (name: string) => {
        try {
          return require.resolve(name);
        } catch (error: any) {
          return error.code;
        }
      };
      console.log(find(["node", "zlib"].join(":")), find("_nowhere"));
    `);
    expect(build.stderr).not.toContain("--only-named-modules");
    expect(stdout).toBe("node:zlib MODULE_NOT_FOUND\n");
  });

  test("a computed name that can only be a file keeps no module", async () => {
    const { build, stdout } = await buildAndRun(`
      const load = (name: string) => import("./parts/" + name).then(() => "there", () => "not there");
      console.log(await load(process.argv[9] ?? "none"));
    `);
    expect(build.stderr).not.toContain("--only-named-modules");
    expect(stdout).toBe("not there\n");
  });

  test("names the first place that loads a module by a computed name", async () => {
    const source = `
      const settings = process.cwd() + "/settings.ts";
      if (process.argv.length > 9) await import(settings);
      if (process.argv.length > 9) require(settings);
      console.log("ran");
    `;
    const { build, stdout } = await buildAndRun(source);
    expect(build.stderr).toContain("the program loads a module by a computed name at app.ts:3");
    expect(build.stderr).toContain("but no code: for that, build with --keep=build:transpiler");
    expect(stdout).toBe("ran\n");
    const kept = await buildAndRun(source, "--keep=build:transpiler");
    expect(kept.build.stderr).not.toContain("--keep=build:transpiler");
  });

  const generated = `
    async function* chunks() {
      yield "a";
      yield "b";
    }
  `;
  test.concurrent.each([
    [
      "fs.watch with a pattern to ignore",
      `
        import { watch } from "node:fs";
        watch(process.cwd(), { ignore: "*.log" }).close();
        console.log("closed");
      `,
      "closed\n",
    ],
    [
      "RedisClient over TLS",
      `
        const client = new Bun.RedisClient("rediss://127.0.0.1:1", { tls: { rejectUnauthorized: false }, autoReconnect: false });
        console.log(await client.connect().then(() => "connected", () => "refused"));
      `,
      "refused\n",
    ],
    [
      "a printed PerformanceMark",
      `console.log(new PerformanceMark("a", { startTime: 5 }));`,
      `PerformanceMark {\n  name: 'a',\n  entryType: 'mark',\n  startTime: 5,\n  duration: 0,\n  detail: null\n}\n`,
    ],
    [
      "textStream() of a body that is a stream",
      `${generated} for await (const text of new Response(chunks()).textStream()) console.log(text);`,
      "a\nb\n",
    ],
    [
      "the body of a Response from a generator",
      `${generated} for await (const chunk of new Response(chunks()).body) console.log(chunk.length);`,
      "1\n1\n",
    ],
  ])("has what %s needs", async (_, source, expected) => {
    const { stdout, stderr, exitCode } = await buildAndRun(source);
    expect({ stdout, stderr, exitCode }).toEqual({ stdout: expected, stderr: "", exitCode: 0 });
  });

  describe("bunfig.toml beside the program", () => {
    const files = {
      "app.ts": `console.log("ENTRY");`,
      "preload.ts": `import { word } from "./word"; const text: string = word; console.log(text);`,
      "word.ts": `export const word = "PRELOAD" as const;`,
      "bunfig.toml": `preload = ["./preload.ts"]\nlogLevel = "error"\n[console]\ndepth = 5\n[define]\nUNUSED = "1"\n[install]\nlinker = "isolated"\npublicHoistPattern = ["a*"]\n`,
    };
    const unread = "bunfig.toml is not read at the start, --compile-autoload-bunfig reads it";

    test.concurrent.each([[[]], [["--no-cut"]]])("is not read, and the build says so: %p", async flags => {
      const { build, stdout, stderr, exitCode } = await buildFilesAndRun(files, ...flags);
      expect(build.stdout).toContain(unread);
      expect(build.stderr).toContain("bunfig.toml sets preload, console.depth, and the executable does not read it");
      expect(build.stderr).toContain("--compile-autoload-bunfig");
      expect({ stdout, stderr, exitCode }).toEqual({ stdout: "ENTRY\n", stderr: "", exitCode: 0 });
    });

    test.concurrent("brings no warning if a program would not follow it, or if the build was told", async () => {
      const other = { ...files, "bunfig.toml": `logLevel = "error"\n[test]\npreload = ["./preload.ts"]\n` };
      const [silent, told] = await Promise.all([
        buildFilesAndRun(other),
        buildFilesAndRun(files, "--no-compile-autoload-bunfig"),
      ]);
      expect(silent.build.stdout).toContain(unread);
      expect([silent.build.stderr, told.build.stderr]).toEqual([
        expect.not.stringContaining("bunfig.toml sets"),
        expect.not.stringContaining("bunfig.toml sets"),
      ]);
    });

    test.concurrent.each([[[]], [["--no-cut"]]])("runs what it preloads with --compile-autoload-bunfig: %p", async flags => {
      const { build, stdout, stderr, exitCode } = await buildFilesAndRun(files, "--compile-autoload-bunfig", ...flags);
      expect(build.stdout).not.toContain(unread);
      expect(build.stdout).toContain("bunfig.toml");
      expect(build.stderr).not.toContain("bunfig.toml sets");
      expect({ stdout, stderr, exitCode }).toEqual({ stdout: "PRELOAD\nENTRY\n", stderr: "", exitCode: 0 });
    });
  });

  test.concurrent.each(["advanced", "json"] as const)("a child talks to its parent, which chooses %s", async serialization => {
    using dir = tempDir("lokma-cut-child", {
      "hears.ts": `process.on("message", m => { console.log(JSON.stringify(m)); process.exit(0); });`,
      "says.ts": `process.send!({ ready: true }); process.disconnect();`,
    });
    const cwd = String(dir);
    const talk = async (name: string) => {
      const build = await run([bunExe(), "build", "--compile", "--sealed", `${name}.ts`, "--outfile", name], cwd);
      expect(build.exitCode).toBe(0);
      const { promise: heard, resolve } = Promise.withResolvers<unknown>();
      await using child = Bun.spawn({
        cmd: [join(cwd, name)],
        cwd,
        env: bunEnv,
        stdout: "pipe",
        stderr: "pipe",
        serialization,
        ipc: message => resolve(message),
      });
      if (name === "hears") child.send({ hello: "w" });
      const [stdout, stderr, exitCode] = await Promise.all([child.stdout.text(), child.stderr.text(), child.exited]);
      resolve(undefined);
      return { stdout, stderr, exitCode, heard: await heard };
    };
    const [hears, says] = await Promise.all([talk("hears"), talk("says")]);
    expect(hears).toEqual({ stdout: `{"hello":"w"}\n`, stderr: "", exitCode: 0, heard: undefined });
    expect(says).toEqual({ stdout: "", stderr: "", exitCode: 0, heard: { ready: true } });
  });

  test("a server takes a certificate that is not under tls", async () => {
    const { stdout, stderr, exitCode } = await buildAndRun(`
      const { key, cert } = ${JSON.stringify({ key: tls.key, cert: tls.cert })};
      using server = Bun.serve({ port: 0, key, cert, fetch: () => new Response("served") });
      console.log(server.url.protocol);
    `);
    expect({ stdout, stderr, exitCode }).toEqual({ stdout: "https:\n", stderr: "", exitCode: 0 });
  });

  test("steps back for a flag that works on the whole runtime", async () => {
    const { build, stdout } = await buildAndRun(`console.log("hello");`, "--trim-locales=en");
    expect(build.stderr).toContain("--trim-locales works on the whole runtime");
    expect(stdout).toBe("hello\n");
  });
});

test("--no-cut asks for --sealed", async () => {
  using dir = tempDir("lokma-cut", { "app.ts": "" });
  const { stderr, exitCode } = await run([bunExe(), "build", "--compile", "--no-cut", "app.ts"], String(dir));
  expect(stderr).toContain("--no-cut requires --sealed");
  expect(exitCode).toBe(1);
});

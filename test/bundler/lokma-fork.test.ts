import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, isWindows, tempDir } from "harness";
import { join } from "path";
import { canTrim } from "./compile-trim-features";

const TIMEOUT = 120_000;

const program = {
  "main.ts": `
    import { fork } from "node:child_process";
    import { join } from "node:path";
    import { own } from "./lib/own.cjs";
    const depth = Number(process.env.LOKMA_DEPTH ?? 0);
    console.log("main", depth, process.argv.slice(2).map(word => word.split(/[\\\\/]/).pop()).join(" "));
    if (depth < 3) {
      const ways: Record<string, () => string> = {
        source: () => __filename,
        lib: () => own,
        worker: () => join(__dirname, "worker.ts"),
        given: () => process.env.LOKMA_FILE!,
        self: () => process.execPath,
      };
      try {
        const child = fork(ways[process.env.LOKMA_WAY!](), ["one"], {
          env: { ...process.env, LOKMA_DEPTH: String(depth + 1) },
        });
        child.on("error", error => console.log("error event", error.message));
        child.on("message", message => console.log("message", JSON.stringify(message)));
        child.on("exit", code => console.log("exit", depth, code));
      } catch (error: any) {
        console.log("thrown", error.code, error.message);
      }
    }
  `,
  "worker.ts": `process.send!("worker " + process.argv.slice(2).join(" ")); process.disconnect!();`,
  "lib/own.cjs": `exports.own = __filename;`,
};

const onDisk = {
  "there.ts": program["worker.ts"],
};

async function build(source: string, executable: string, flags: string[], entries: string[]) {
  await using proc = Bun.spawn({
    cmd: [bunExe(), "build", "--compile", ...flags, ...entries, "--outfile", executable],
    cwd: source,
    env: bunEnv,
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  if (exitCode !== 0) throw new Error(stdout + stderr);
}

async function run(executable: string, cwd: string, env: Record<string, string>) {
  await using proc = Bun.spawn({
    cmd: [executable],
    cwd,
    env: { ...bunEnv, ...env },
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  const lines = stdout
    .split(/\r?\n/)
    .map(line => line.trim())
    .filter(Boolean);
  return { lines, stderr, exitCode };
}

function sentence(path: string, runsOnlyCompiledCode: boolean) {
  const how = runsOnlyCompiledCode ? "" : ", or build with --no-trim and without --sealed to run it from disk";
  return `error: Cannot fork '${path}': it isn't in this executable, which can't run a file from disk. Pass the file to the build as another entry point${how}`;
}

type Form = {
  flags: string[];
  runsFromDisk: boolean;
  runsOnlyCompiledCode: boolean;
};

const forms: Form[] = [
  { flags: [], runsFromDisk: true, runsOnlyCompiledCode: false },
  { flags: ["--no-trim"], runsFromDisk: true, runsOnlyCompiledCode: false },
  ...(canTrim
    ? [
        { flags: ["--trim"], runsFromDisk: false, runsOnlyCompiledCode: false },
        { flags: ["--sealed"], runsFromDisk: false, runsOnlyCompiledCode: false },
        { flags: ["--sealed", "--no-cut"], runsFromDisk: false, runsOnlyCompiledCode: false },
      ]
    : []),
  { flags: ["--aot"], runsFromDisk: false, runsOnlyCompiledCode: true },
  { flags: ["--aot", "--aot-allow-code-from-disk"], runsFromDisk: true, runsOnlyCompiledCode: false },
];

describe.each(forms)("fork() in an executable $flags", ({ flags, runsFromDisk, runsOnlyCompiledCode }) => {
  test.each([
    ["./main.ts", false],
    ["./main.ts and ./worker.ts", true],
  ])(
    "built from %s",
    async (_, holdsWorker) => {
      using source = tempDir("lokma-fork", program);
      using disk = tempDir("lokma-fork-disk", onDisk);
      using elsewhere = tempDir("lokma-fork-elsewhere", {});
      const executable = join(String(elsewhere), isWindows ? "app.exe" : "app");
      await build(String(source), executable, flags, ["./main.ts", ...(holdsWorker ? ["./worker.ts"] : [])]);

      const workerPath = join(String(source), "worker.ts");
      const libPath = join(String(source), "lib", "own.cjs");
      const there = join(String(disk), "there.ts");
      const missing = join(String(disk), "_missing.ts");

      const again = (name: string) => {
        const said = runsOnlyCompiledCode ? "one" : `${name} one`;
        const lines = ["main 0", `main 1 ${said}`, `main 2 ${said}`, `main 3 ${said}`];
        return { lines: [...lines, "exit 2 0", "exit 1 0", "exit 0 0"], refusal: [] };
      };
      const answered = { lines: ["main 0", `message "worker one"`, "exit 0 0"], refusal: [] };
      const failed = { lines: ["main 0", "exit 0 1"], refusal: [] };
      const refused = (path: string) => ({
        lines: ["main 0", "exit 0 1"],
        refusal: [sentence(path, runsOnlyCompiledCode)],
      });
      const fromDisk = (path: string) => (runsFromDisk ? answered : refused(path));
      const nowhere = (path: string) => (runsFromDisk ? failed : refused(path));

      const cases: [way: string, file: string, expected: { lines: string[]; refusal: string[] }][] = [
        ["source", "", again("main.ts")],
        ["lib", "", runsOnlyCompiledCode ? refused(libPath) : again("own.cjs")],
        ["worker", "", holdsWorker ? answered : fromDisk(workerPath)],
        ["given", there, fromDisk(there)],
        ["given", missing, nowhere(missing)],
        ["given", "./there.ts", fromDisk("./there.ts")],
        ["given", "./_missing.ts", nowhere("./_missing.ts")],
      ];

      const found = [];
      for (const [way, file] of cases) {
        const { lines, stderr, exitCode } = await run(executable, String(disk), { LOKMA_WAY: way, LOKMA_FILE: file });
        const refusal = stderr.split(/\r?\n/).filter(line => line.includes("Cannot fork"));
        found.push({ way, file, lines, refusal, exitCode });
      }
      expect(found).toEqual(cases.map(([way, file, expected]) => ({ way, file, ...expected, exitCode: 0 })));
    },
    TIMEOUT,
  );
});

async function buildAndRun(
  files: Record<string, string>,
  flags: string[],
  env: Record<string, string> = {},
  args: string[] = [],
) {
  using source = tempDir("lokma-fork-child", files);
  using elsewhere = tempDir("lokma-fork-elsewhere", {});
  const executable = join(String(elsewhere), isWindows ? "app.exe" : "app");
  const main = Object.keys(files)[0];
  await build(String(source), executable, flags, [`./${main}`]);
  await using proc = Bun.spawn({
    cmd: [executable, ...args],
    cwd: String(elsewhere),
    env: { ...bunEnv, ...env },
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  return { stdout: stdout.replaceAll("\r\n", "\n"), stderr: stderr.replaceAll("\r\n", "\n"), exitCode };
}

const forksNothing = (options: string) => `
  const { fork } = require("node:child_process");
  const depth = Number(process.env.LOKMA_DEPTH ?? 0);
  process.on("exit", () => console.log("exit handler", depth));
  console.log("top", depth);
  if (depth < 3) {
    const env = { ...process.env, LOKMA_DEPTH: String(depth + 1) };
    const child = fork(["./_missing", "js"].join("."), [], { env, ${options} });
    let said = "";
    child.stderr?.on("data", data => (said += data));
    child.on("close", () => said && console.log(JSON.stringify(said)));
    child.on("exit", code => console.log("exit", depth, code));
  }
`;

test.concurrent.each([[["--aot"]], [["--aot", "--compile-exec-argv=--smol"]]])(
  "the child of a refused fork() runs nothing of the program %p",
  async flags => {
    expect(await buildAndRun({ "main.cjs": forksNothing("") }, flags)).toEqual({
      stdout: "top 0\nexit 0 1\nexit handler 0\n",
      stderr: sentence("./_missing.js", true) + "\n",
      exitCode: 0,
    });
  },
  TIMEOUT,
);

test.concurrent(
  "the sentence of a refused fork() with { silent: true } comes through child.stderr",
  async () => {
    const said = JSON.stringify(sentence("./_missing.js", true) + "\n");
    expect(await buildAndRun({ "main.cjs": forksNothing("silent: true") }, ["--aot"])).toEqual({
      stdout: `top 0\nexit 0 1\n${said}\nexit handler 0\n`,
      stderr: "",
      exitCode: 0,
    });
  },
  TIMEOUT,
);

const printsArguments = { "main.js": `console.log("ran", process.argv.slice(2).join(" "));` };
const word = "--bun-fork-refused=./_missing.js";

test.concurrent(
  "the child of a refused fork() skips the words of BUN_OPTIONS",
  async () => {
    const env = { BUN_OPTIONS: "--smol", NODE_CHANNEL_FD: "3" };
    expect(await buildAndRun(printsArguments, [], env, [word])).toEqual({
      stdout: "",
      stderr: sentence("./_missing.js", false) + "\n",
      exitCode: 1,
    });
  },
  TIMEOUT,
);

test.concurrent(
  "the word of a refused fork() is an argument of the program when nothing forked it",
  async () => {
    expect(await buildAndRun(printsArguments, [], {}, [word])).toEqual({
      stdout: `ran ${word}\n`,
      stderr: "",
      exitCode: 0,
    });
  },
  TIMEOUT,
);

test.concurrent(
  "fork(process.execPath) starts the program again",
  async () => {
    using source = tempDir("lokma-fork-self", program);
    using elsewhere = tempDir("lokma-fork-elsewhere", {});
    const executable = join(String(elsewhere), isWindows ? "app.exe" : "app");
    await build(String(source), executable, [], ["./main.ts"]);
    const { lines, exitCode } = await run(executable, String(elsewhere), { LOKMA_WAY: "self" });
    expect(lines.filter(line => line.startsWith("main ")).length).toBe(4);
    expect(lines.filter(line => line.startsWith("thrown "))).toEqual([]);
    expect(exitCode).toBe(0);
  },
  TIMEOUT,
);

test.concurrent(
  "cluster.fork() of a file that the executable can't run gives a worker that ends with 1",
  async () => {
    const main = `
      import cluster from "node:cluster";
      if (cluster.isPrimary && !process.env.LOKMA_DEPTH) {
        process.env.LOKMA_DEPTH = "1";
        cluster.setupPrimary({ exec: "./_missing.js" });
        cluster.fork().on("exit", code => console.log("worker exit", code));
      } else {
        console.log("ran again");
      }
    `;
    expect(await buildAndRun({ "main.mjs": main }, ["--aot"])).toEqual({
      stdout: "worker exit 1\n",
      stderr: sentence("./_missing.js", true) + "\n",
      exitCode: 0,
    });
  },
  TIMEOUT,
);

test.concurrent(
  "an executable doesn't hold the folder of its build where the program doesn't say it",
  async () => {
    using source = tempDir("lokma-fork-folder", {
      "main.ts": `import "./lib/other";\nconsole.log("main");`,
      "lib/other.ts": `export {};`,
      "worker.ts": `console.log("worker");`,
    });
    using elsewhere = tempDir("lokma-fork-elsewhere", {});
    const executable = join(String(elsewhere), isWindows ? "app.exe" : "app");
    await build(String(source), executable, [], ["./main.ts", "./worker.ts"]);
    const bytes = Buffer.from(await Bun.file(executable).bytes());
    expect(bytes.includes(String(source))).toBe(false);
  },
  TIMEOUT,
);

test.concurrent(
  "an --aot build says once for each module that can fork that the file has to be an entry point",
  async () => {
    using source = tempDir("lokma-fork-note", {
      "main.mjs": `
        import { fork } from "node:child_process";
        import "./cluster.cjs";
        import "./spawns.mjs";
        if (process.argv[2]) fork(process.argv[2]), fork(process.argv[3]);
      `,
      "cluster.cjs": `const cluster = require("cluster"); if (process.argv[4]) cluster.setupPrimary({ exec: process.argv[4] });`,
      "spawns.mjs": `import { spawn } from "node:child_process"; if (process.argv[5]) spawn(process.argv[5]);`,
    });
    const notes = async (flags: string[]) => {
      await using proc = Bun.spawn({
        cmd: [bunExe(), "build", "--compile", ...flags, "./main.mjs", "--outfile", join(String(source), "app")],
        cwd: String(source),
        env: bunEnv,
        stdout: "pipe",
        stderr: "pipe",
      });
      const [stderr, exitCode] = await Promise.all([proc.stderr.text(), proc.exited]);
      expect(exitCode).toBe(0);
      return stderr
        .split(/\r?\n/)
        .filter(line => line.includes(" calls "))
        .map(line => line.slice(line.indexOf(":") + 2).split(": a file")[0])
        .sort();
    };
    expect(await notes(["--aot"])).toEqual(["cluster.cjs calls cluster.setupPrimary()", "main.mjs calls fork()"]);
    expect(await notes([])).toEqual([]);
  },
  TIMEOUT,
);

test.concurrent(
  "a build doesn't record the files that an earlier build of the same process has read",
  async () => {
    using first = tempDir("lokma-fork-earlier", {
      "main.ts": `import { own } from "./own.cjs"; console.log(own);`,
      "own.cjs": program["lib/own.cjs"],
    });
    using second = tempDir("lokma-fork-later", program);
    const builds = `
      for (const root of ${JSON.stringify([String(first), String(second)])}) {
        const built = await Bun.build({ entrypoints: [root + "/main.ts"], compile: { outfile: root + "/app" }, target: "bun" });
        if (!built.success) throw new AggregateError(built.logs);
      }
    `;
    await using proc = Bun.spawn({ cmd: [bunExe(), "-e", builds], env: bunEnv, stdout: "pipe", stderr: "pipe" });
    const [stderr, exitCode] = await Promise.all([proc.stderr.text(), proc.exited]);
    expect({ stderr, exitCode }).toEqual({ stderr: "", exitCode: 0 });
    const gone = join(String(first), "own.cjs");
    await Bun.file(gone).delete();
    const ran = await run(join(String(second), isWindows ? "app.exe" : "app"), String(second), {
      LOKMA_WAY: "given",
      LOKMA_FILE: gone,
    });
    expect(ran.lines).toEqual(["main 0", "exit 0 1"]);
  },
  TIMEOUT,
);

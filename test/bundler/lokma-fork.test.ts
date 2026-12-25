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
        return ["main 0", `main 1 ${said}`, `main 2 ${said}`, `main 3 ${said}`, "exit 2 0", "exit 1 0", "exit 0 0"];
      };
      const answered = ["main 0", `message "worker one"`, "exit 0 0"];
      const failed = ["main 0", "exit 0 1"];
      const refused = (path: string) => {
        const how = runsOnlyCompiledCode ? "" : ", or build with --no-trim and without --sealed to run it from disk";
        return [
          "main 0",
          `thrown ERR_MODULE_NOT_FOUND Cannot fork '${path}': it isn't in this executable, which can't run a file from disk. Pass the file to the build as another entry point${how}`,
        ];
      };
      const fromDisk = (path: string) => (runsFromDisk ? answered : refused(path));
      const nowhere = (path: string) => (runsFromDisk ? failed : refused(path));

      const cases: [way: string, file: string, lines: string[]][] = [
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
        const { lines, exitCode } = await run(executable, String(disk), { LOKMA_WAY: way, LOKMA_FILE: file });
        found.push({ way, file, lines, exitCode });
      }
      expect(found).toEqual(cases.map(([way, file, lines]) => ({ way, file, lines, exitCode: 0 })));
    },
    TIMEOUT,
  );
});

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

test.concurrent.skipIf(!canTrim)(
  "cluster.fork() of a file that the executable can't run throws",
  async () => {
    using source = tempDir("lokma-fork-cluster", {
      "main.mjs": `
        import cluster from "node:cluster";
        if (cluster.isPrimary && !process.env.LOKMA_DEPTH) {
          process.env.LOKMA_DEPTH = "1";
          cluster.setupPrimary({ exec: "./_missing.js" });
          try {
            cluster.fork();
          } catch (error) {
            console.log("thrown", error.code, Object.keys(cluster.workers).length);
          }
        }
      `,
    });
    using elsewhere = tempDir("lokma-fork-elsewhere", {});
    const executable = join(String(elsewhere), isWindows ? "app.exe" : "app");
    await build(String(source), executable, ["--sealed"], ["./main.mjs"]);
    expect(await run(executable, String(elsewhere), {})).toEqual({
      lines: ["thrown ERR_MODULE_NOT_FOUND 0"],
      stderr: "",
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

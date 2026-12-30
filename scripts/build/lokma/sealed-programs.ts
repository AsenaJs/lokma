/**
 * A check of the trimmable link: the executable builds six small programs with `--compile --sealed`, plain and with
 * `--minify`, and each has to run and print what it should. A cut that leaves out something a program needs passes every
 * check that looks at the link alone, and shows only here.
 *
 *   bun scripts/build/lokma/sealed-programs.ts <lokma executable>
 *
 * The programs: hello, base64, `setTimeout`, a server that answers once, `node:fs`, `fetch`. Nothing goes over the network but
 * 127.0.0.1. Exit code 1 when one of the twelve does not build or does not print what it should.
 *
 * hello is also built without `--sealed`, and neither of the two may be larger than `mostBytes`. One reference from code that
 * always stays to a table of data brings the whole table into every program, and no output shows it: on 30 December 2026 that
 * were 5.65 MB for a program that names no language.
 */
import { spawnSync } from "node:child_process";
import { mkdtempSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";

const programs = [
  { name: "hello", prints: "hello", source: 'console.log("hello");\n' },
  { name: "base64", prints: "sealed MQ==", source: 'console.log(atob("c2VhbGVk"), btoa("1"));\n' },
  { name: "setTimeout", prints: "later", source: 'setTimeout(() => console.log("later"), 1);\n' },
  {
    name: "server",
    prints: "served",
    source: `const server = Bun.serve({ port: 0, fetch: () => new Response("served") });
console.log(await (await fetch(server.url)).text());
await server.stop(true);
`,
  },
  {
    name: "node-fs",
    prints: "kept",
    source: `import { readFileSync, rmSync, writeFileSync } from "node:fs";
writeFileSync("kept.txt", "kept");
console.log(readFileSync("kept.txt", "utf8"));
rmSync("kept.txt");
`,
  },
  {
    name: "fetch",
    prints: "fetched",
    source: `const listener = Bun.listen({
  hostname: "127.0.0.1",
  port: 0,
  socket: {
    data(socket) {
      socket.end("HTTP/1.1 200 OK\\r\\nContent-Length: 7\\r\\nConnection: close\\r\\n\\r\\nfetched");
    },
  },
});
console.log(await (await fetch("http://127.0.0.1:" + listener.port + "/")).text());
listener.stop(true);
`,
  },
];

/**
 * The most bytes of hello, plain and with `--sealed`. The plain one has some room above what it had on Linux x64 on 30 December
 * 2026, 17,056,624 bytes. The sealed one has none, so that every growth is seen. Whoever raises a number says in the commit what
 * the bytes are for.
 */
const mostBytes: Record<string, { plain: number; sealed: number }> = {
  "linux-x64": { plain: 17_500_000, sealed: 3_336_720 },
};

const [given] = process.argv.slice(2);
if (!given) throw new Error("usage: bun scripts/build/lokma/sealed-programs.ts <lokma executable>");
const executable = resolve(given);
const env: NodeJS.ProcessEnv = { ...process.env, BUN_DEBUG_QUIET_LOGS: "1" };
for (const name of ["LOKMA_CUT", "BUN_OPTIONS", "BUN_BE_BUN"]) delete env[name];
const folder = mkdtempSync(join(tmpdir(), "sealed-programs-"));
const failures: string[] = [];

function run(command: string, args: string[], timeout: number) {
  const child = spawnSync(command, args, { cwd: folder, env, timeout, encoding: "utf8" });
  return {
    ok: child.status === 0,
    out: child.stdout?.trim() ?? "",
    end: child.status ?? child.signal ?? child.error?.message,
    said: `${child.stdout ?? ""}${child.stderr ?? ""}`.trim().slice(-600),
  };
}

function checkSize(form: "plain" | "sealed", flags: string[]) {
  const most = mostBytes[`${process.platform}-${process.arch}`]?.[form];
  if (most === undefined) return;
  const built = run(executable, ["build", "--compile", ...flags, "hello.js", "--outfile", "measured"], 120_000);
  if (!built.ok) return void failures.push(`hello ${form} does not build, it ends with ${built.end}: ${built.said}`);
  const { size } = statSync(join(folder, "measured"));
  console.log(`hello ${form}: ${size} bytes, at most ${most}`);
  if (size > most) failures.push(`hello ${form} has ${size} bytes, ${size - most} more than it may have`);
  rmSync(join(folder, "measured"), { force: true });
}

try {
  for (const { name, prints, source } of programs) {
    writeFileSync(join(folder, `${name}.js`), source);
    for (const minify of [[], ["--minify"]]) {
      const what = [name, ...minify].join(" ");
      const built = run(executable, ["build", "--compile", "--sealed", ...minify, `${name}.js`, "--outfile", "program"], 120_000);
      if (!built.ok) {
        failures.push(`${what} does not build, it ends with ${built.end}: ${built.said}`);
        continue;
      }
      const ran = run(join(folder, "program"), [], 30_000);
      if (!ran.ok || ran.out !== prints) failures.push(`${what} ends with ${ran.end} and says: ${ran.said}`);
      rmSync(join(folder, "program"), { force: true });
    }
  }
  checkSize("plain", []);
  checkSize("sealed", ["--sealed"]);
} finally {
  rmSync(folder, { recursive: true, force: true });
}

if (failures.length) {
  console.error(`sealed programs: ${failures.length} of ${programs.length * 2 + 2} checks fail\n${failures.join("\n")}`);
  process.exit(1);
}

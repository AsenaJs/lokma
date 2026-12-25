/**
 * A check of the trimmable link: the executable builds five small programs with `--compile --sealed`, plain and with
 * `--minify`, and each has to run and print what it should. A cut that leaves out something a program needs passes every
 * check that looks at the link alone, and shows only here.
 *
 *   bun scripts/build/lokma/sealed-programs.ts <lokma executable>
 *
 * The programs: hello, `setTimeout`, a server that answers once, `node:fs`, `fetch`. Nothing goes over the network but
 * 127.0.0.1. Exit code 1 when one of the ten does not build or does not print what it should.
 */
import { spawnSync } from "node:child_process";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";

const programs = [
  { name: "hello", prints: "hello", source: 'console.log("hello");\n' },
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
} finally {
  rmSync(folder, { recursive: true, force: true });
}

if (failures.length) {
  console.error(`sealed programs: ${failures.length} of ${programs.length * 2} fail\n${failures.join("\n")}`);
  process.exit(1);
}

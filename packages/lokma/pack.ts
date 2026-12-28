const { execFileSync } = require("node:child_process");
const { chmodSync, copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } = require("node:fs");
const { tmpdir } = require("node:os");
const { dirname, join, resolve } = require("node:path");
const { parseArgs } = require("node:util");

const source: string = __dirname;
const main = JSON.parse(readFileSync(join(source, "package.json"), "utf8"));
const versionFile: string = join(source, "..", "..", "src", "lokma", "version.json");
if (existsSync(versionFile)) {
  main.version = JSON.parse(readFileSync(versionFile, "utf8"));
  for (const name of Object.keys(main.optionalDependencies ?? {})) main.optionalDependencies[name] = main.version;
}

const systems: Record<string, { os: string; cpu: string; libc?: string; title: string }> = {
  "linux-x64": { os: "linux", cpu: "x64", libc: "glibc", title: "Linux x64 (glibc)" },
  "linux-arm64": { os: "linux", cpu: "arm64", libc: "glibc", title: "Linux arm64 (glibc)" },
  "darwin-arm64": { os: "darwin", cpu: "arm64", title: "macOS on Apple chips" },
};

const packageName = (system: string): string => `@asenajs/lokma-${system}`;
const named: string = Object.keys(main.optionalDependencies ?? {}).sort().join(", ");
const ours: string = Object.keys(systems).map(packageName).sort().join(", ");
if (named !== ours) {
  console.error(`package.json has to name exactly ${ours} in optionalDependencies, it names: ${named}`);
  process.exit(1);
}

const { values } = parseArgs({
  options: {
    system: { type: "string" },
    binary: { type: "string" },
    out: { type: "string" },
    commit: { type: "string" },
  },
});

function usage(): never {
  console.error("pack.ts --commit <commit> --out <folder> [--system <" + Object.keys(systems).join(" | ") + "> --binary <file>]");
  console.error("<commit> is the whole hash (40 digits) of the commit of this source.");
  process.exit(1);
}

if (!values.out || Boolean(values.system) !== Boolean(values.binary)) usage();
if (values.system && !Object.hasOwn(systems, values.system)) usage();
if (!/^[0-9a-f]{40}$/.test(values.commit ?? "")) usage();

const out: string = resolve(values.out);
mkdirSync(out, { recursive: true });
const staging: string = mkdtempSync(join(tmpdir(), "lokma-pack-"));

function add(from: string, to: string, mode: number = 0o644): void {
  const target = join(staging, to);
  mkdirSync(dirname(target), { recursive: true });
  copyFileSync(from, target);
  chmodSync(target, mode);
}

function write(to: string, text: string): void {
  writeFileSync(join(staging, to), text);
  chmodSync(join(staging, to), 0o644);
}

try {
  const licenses: string = readFileSync(join(source, "LICENSES.md"), "utf8");
  if (!licenses.includes("__LOKMA_COMMIT__")) throw new Error("LICENSES.md has no place for the commit");
  write("LICENSES.md", licenses.replaceAll("__LOKMA_COMMIT__", values.commit));
  if (values.system) {
    const { os, cpu, libc, title } = systems[values.system];
    const name = packageName(values.system);
    add(values.binary, "bin/lokma", 0o755);
    write(
      "README.md",
      `# ${name}\n\nThe program of [Lokma](https://www.npmjs.com/package/@asenajs/lokma) for ${title}. Do not install this package by itself: \`npm install -g @asenajs/lokma\` picks it.\n`,
    );
    write(
      "package.json",
      JSON.stringify(
        {
          name,
          version: main.version,
          description: `The program of lokma for ${title}.`,
          homepage: main.homepage,
          bugs: main.bugs,
          repository: main.repository,
          license: "SEE LICENSE IN LICENSES.md",
          os: [os],
          cpu: [cpu],
          ...(libc ? { libc: [libc] } : {}),
          preferUnplugged: true,
          publishConfig: { access: "public" },
        },
        null,
        2,
      ) + "\n",
    );
  } else {
    if (!readFileSync(join(source, "bin", "lokma"), "utf8").startsWith("#!")) {
      throw new Error("bin/lokma is not the start file: an install in this folder has put a program in its place");
    }
    add(join(source, "bin", "lokma"), "bin/lokma", 0o755);
    add(join(source, "lib", "find.js"), "lib/find.js");
    add(join(source, "install.js"), "install.js");
    add(join(source, "README.md"), "README.md");
    write("package.json", JSON.stringify(main, null, 2) + "\n");
  }
  const [program, ...start] = process.versions.bun
    ? [process.execPath, "pm", "pack", "--destination"]
    : ["npm", "pack", "--pack-destination"];
  execFileSync(program, [...start, out, "--ignore-scripts"], { cwd: staging, stdio: "inherit" });
} finally {
  rmSync(staging, { recursive: true, force: true });
}

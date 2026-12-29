import { expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";

const files = {
  "big.mjs": `export const data = Array.from({ length: 20000 }, (_, i) => "s" + i + "-" + Math.random());`,
  "leak.mjs": `
    import { createRequire } from "node:module";
    import fs from "node:fs";
    const require = createRequire(import.meta.url);
    const path = import.meta.dir + "/big.mjs";
    const way = process.argv[2];
    const refs = [];
    const keep = ns => { if (refs.length < 10) refs.push(new WeakRef(ns)); };
    const round = async () => { keep(await import(path)); delete require.cache[path]; };
    const waits = {
      timeout: go => setTimeout(go, 0),
      immediate: go => setImmediate(go),
      tick: go => process.nextTick(go),
      file: go => fs.readFile(path, () => go()),
    };
    const run = async rounds => {
      if (way === "serve") {
        await using server = Bun.serve({ port: 0, async fetch() { await round(); return new Response("ok"); } });
        for (let i = 0; i < rounds; i++) await (await fetch(server.url)).text();
      } else if (way === "sync") {
        for (let i = 0; i < rounds; i++) { keep(require(path)); delete require.cache[path]; }
      } else {
        for (let i = 0; i < rounds; i++) { await round(); await new Promise(waits[way]); }
      }
      await new Promise(go => setTimeout(go, 1));
      Bun.gc(true);
      return process.memoryUsage.rss() / 1024 / 1024;
    };
    const before = await run(15);
    const grown = (await run(60)) - before;
    console.log(JSON.stringify({ alive: refs.filter(ref => ref.deref()).length, grown }));
  `,
  "leaf.mjs": `export const name = "leaf";`,
  "held.mjs": `
    const secret = {};
    export function read() { return [secret, import.meta.file]; }
    export class Held { #own = secret; get own() { return this.#own; } }
    export function* count() { while (true) yield secret; }
    export const later = () => import("./leaf.mjs").then(leaf => leaf.name);
    export const timer = new Promise(go => setTimeout(() => go(secret), 5));
    export * from "node:path";
    export * as again from "./child.mjs";
    export { secret };
  `,
  "child.mjs": `export let value = 1; export const add = () => ++value;`,
  "importer.mjs": `export const ask = () => import("./asked.mjs");`,
  "asked.mjs": `import "./deletes.mjs"; import "./waits.mjs"; export const asked = import.meta.file;`,
  "deletes.mjs": `drop("importer.mjs");`,
  "waits.mjs": `await 0;`,
  "used.mjs": `
    import { createRequire } from "node:module";
    const require = createRequire(import.meta.url);
    const dir = import.meta.dir + "/";
    globalThis.drop = (...names) => {
      for (const name of names) delete require.cache[dir + name];
      for (let i = 0; i < 20; i++) { require("./leaf.mjs"); delete require.cache[dir + "leaf.mjs"]; }
    };
    const collected = async () => { await new Promise(go => setTimeout(go, 0)); Bun.gc(true); };
    const { read, Held, count, later, timer, secret, again, join } = await import("./held.mjs");
    const held = new Held(), counted = count();
    drop("held.mjs", "child.mjs");
    await collected();
    const importer = await import("./importer.mjs");
    const second = [import("./child.mjs"), import("./child.mjs")];
    const [first] = await Promise.all([second[0]]);
    drop("child.mjs");
    console.log(JSON.stringify([
      read()[0] === secret, read()[1], held.own === secret, counted.next().value === secret, await later(), (await timer) === secret,
      again.add(), again.value, join("a", "b"), (await importer.ask()).asked, (await second[1]) === first, first.value,
    ]));
  `,
};

// Each deletes modules while the loader itself works with them.
const inHand = {
  "drop.cjs": `
    exports.sweep = () => { for (let i = 0; i < 60; i++) { require("./fresh.mjs"); delete require.cache[__dirname + "/fresh.mjs"]; } };
    exports.clear = () => { for (const key of Object.keys(require.cache)) delete require.cache[key]; };
  `,
  "fresh.mjs": `export const x = {};`,
  "clears.mjs": `import { createRequire } from "node:module"; createRequire(import.meta.url)("./drop.cjs").clear();`,
  "runs.mjs": `
    import { createRequire } from "node:module";
    createRequire(import.meta.url)("./clears.mjs");
    export const v = 42;
  `,
  "after.mjs": `globalThis.after = true;`,
  "running.mjs": `import "./runs.mjs"; import "./after.mjs"; console.log(JSON.stringify(["ran", after]));`,
  "reads.mjs": `export { v } from "./runs.mjs";`,
  "fails.mjs": `import defer * as reads from "./reads.mjs"; globalThis.reads = reads; throw new Error("of another module");`,
  "root.mjs": `import "./runs.mjs"; import "./fails.mjs";`,
  "deferred.mjs": `
    const failed = await import("./root.mjs").then(() => "", error => error.message);
    console.log(JSON.stringify([failed, reads.v]));
  `,
  "made.mjs": `
    import { createRequire } from "node:module";
    const require = createRequire(import.meta.url);
    const { sweep } = require("./drop.cjs");
    const path = import.meta.dir + "/thing.made";
    let depth = 0, inner;
    const exports = {
      __esModule: true,
      get x() {
        if (depth++ === 0) { delete require.cache[path]; inner = require(path).x; delete require.cache[path]; sweep(); }
        return depth;
      },
    };
    Bun.plugin({ name: "made", setup(build) { build.onLoad({ filter: /\\.made$/ }, () => ({ loader: "object", exports })); } });
    await Bun.write(path, "");
    console.log(JSON.stringify([require(path).x > 0, inner > 0]));
  `,
  "stdin.mjs": `export { stdin } from "node:process";`,
  "unread.mjs": `
    import { createRequire } from "node:module";
    const require = createRequire(import.meta.url);
    const { sweep } = require("./drop.cjs");
    let hits = 0;
    for (const [object, name] of [[require("node:tty"), "ReadStream"], [require("node:tty"), "isatty"], [require("node:fs"), "ReadStream"]]) {
      const value = object[name];
      const get = () => { hits++; delete require.cache[import.meta.dir + "/stdin.mjs"]; sweep(); return value; };
      Object.defineProperty(object, name, { configurable: true, enumerable: true, get, set() {} });
    }
    const all = await import("./stdin.mjs");
    console.log(JSON.stringify([typeof all.stdin, hits > 0]));
    process.exit();
  `,
  "sync.mjs": `
    import { createRequire, syncBuiltinESMExports } from "node:module";
    const require = createRequire(import.meta.url);
    const { sweep } = require("./drop.cjs");
    const querystring = require("node:querystring");
    await import("node:querystring");
    const { escape } = querystring;
    let times = 0;
    const get = () => { if (times++ < 3) { delete require.cache["node:querystring"]; sweep(); } return escape; };
    Object.defineProperty(querystring, "escape", { configurable: true, enumerable: true, get });
    syncBuiltinESMExports();
    console.log(JSON.stringify([times > 0]));
  `,
};

async function run(...args: string[]) {
  using dir = tempDir("deleted-modules", { ...files, ...inHand });
  await using proc = Bun.spawn({ cmd: [bunExe(), ...args], cwd: String(dir), env: bunEnv, stdout: "pipe", stderr: "pipe" });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  expect(stderr).toBe("");
  expect(exitCode).toBe(0);
  return JSON.parse(stdout);
}

test.concurrent.each(["timeout", "immediate", "tick", "file", "serve", "sync"])(
  "a module deleted from require.cache is freed: %s",
  async way => {
    const { alive, grown } = await run("leak.mjs", way);
    expect(alive).toBe(0);
    expect(grown).toBeLessThan(20);
  },
  60_000,
);

test("what a deleted module has given away goes on", async () => {
  expect(await run("used.mjs")).toEqual([true, "held.mjs", true, true, "leaf", true, 2, 2, "a/b", "asked.mjs", true, 1]);
});

test.concurrent.each([
  ["running.mjs", ["ran", true]],
  ["deferred.mjs", ["of another module", 42]],
  ["made.mjs", [true, true]],
  ["unread.mjs", ["object", true]],
  ["sync.mjs", [true]],
])("a module that the loader works with can be deleted: %s", async (name, expected) => {
  expect(await run(name)).toEqual(expected);
});
